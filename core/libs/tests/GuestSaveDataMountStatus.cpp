#include "prx/libSceSaveData/include/Api.hpp"
#include "prx/libSceSaveData.native/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/File/include/FileFlags.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include <cerrno>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#endif

namespace {

constexpr std::uint32_t MountReadWrite = 2;
constexpr std::uint32_t MountCreate = 4;
constexpr std::uint32_t MountCreate2 = 32;
constexpr int SaveDataErrorParameter = -2137063424;
constexpr int SaveDataErrorNotInitialized = -2137063423;
constexpr int SaveDataErrorNotMounted = -2137063420;
constexpr int SaveDataErrorBusy = -2137063421;
constexpr int SaveDataErrorNotFound = -2137063416;
constexpr int SaveDataErrorInternal = -2137063413;
constexpr int SaveDataErrorMountFull = -2137063412;

int failures = 0;

void Check(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "savedata mount status check failed: %s\n", what.c_str());
    ++failures;
}

bool MountedCountThrows(std::int32_t reserved, std::uint32_t* count) {
    try {
        static_cast<void>(sceSaveDataGetMountedSaveDataCount(reserved, count));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool PrepareThrows(const SaveDataMountPoint* point, const SaveDataPrepareParam& prepare, int* result) {
    try {
        *result = sceSaveDataPrepare(point, &prepare);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool CommitThrows(std::int32_t resource, std::uint32_t mode, int* result) {
    SaveDataCommitParam commit{};
    commit.resource = resource;
    commit.commit_mode = mode;
    try {
        *result = sceSaveDataCommit(&commit);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool Umount2Throws(std::uint32_t mode, const SaveDataMountPoint* point) {
    try {
        static_cast<void>(sceSaveDataUmount2(mode, point));
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void CheckUnmountedCalls() {
    SaveDataMountPoint point{};
    std::memcpy(point.data, "test", sizeof("test"));
    SaveDataMountInfo info{};
    SaveDataIcon icon{};
    char buf[128]{};
    icon.buf = buf;
    icon.buf_size = sizeof(buf);
    icon.data_size = sizeof(buf);
    std::size_t gotSize = 0;
    SaveDataMount3 nullMount{};
    SaveDataMountResult mountResult{};
    Check(sceSaveDataMount3(nullptr, &mountResult) == SaveDataErrorParameter, "mount3 null mount is PARAMETER");
    Check(sceSaveDataMount3(&nullMount, nullptr) == SaveDataErrorParameter, "mount3 null result is PARAMETER");
    Check(sceSaveDataMount3(&nullMount, &mountResult) == SaveDataErrorParameter, "mount3 null dir_name is PARAMETER");
    Check(sceSaveDataUmount2(0, nullptr) == SaveDataErrorParameter, "umount2 null point is PARAMETER");
    Check(sceSaveDataUmount2(0, reinterpret_cast<const SaveDataMountPoint*>(0x10)) == SaveDataErrorParameter, "umount2 unmapped point is PARAMETER");
    Check(sceSaveDataUmount2(0, &point) == SaveDataErrorNotMounted, "umount2 unmounted point is NOT_MOUNTED");
    Check(sceSaveDataLoadIcon(nullptr, &icon) == SaveDataErrorParameter, "loadIcon null point is PARAMETER");
    Check(sceSaveDataLoadIcon(&point, &icon) == SaveDataErrorNotMounted, "loadIcon unmounted point is NOT_MOUNTED");
    Check(sceSaveDataSaveIcon(nullptr, &icon) == SaveDataErrorParameter, "saveIcon null point is PARAMETER");
    Check(sceSaveDataSaveIcon(&point, &icon) == SaveDataErrorNotMounted, "saveIcon unmounted point is NOT_MOUNTED");
    Check(sceSaveDataSaveIconByPath(&point, "test.png") == SaveDataErrorNotMounted, "saveIconByPath on an absent mount returns NOT_MOUNTED");
    Check(sceSaveDataGetMountInfo(nullptr, &info) == SaveDataErrorParameter, "getMountInfo null point is PARAMETER");
    Check(sceSaveDataGetMountInfo(reinterpret_cast<const SaveDataMountPoint*>(0x10), &info) == SaveDataErrorParameter, "getMountInfo unmapped point is PARAMETER");
    Check(sceSaveDataGetMountInfo(&point, nullptr) == SaveDataErrorParameter, "getMountInfo null info is PARAMETER");
    Check(sceSaveDataGetMountInfo(&point, &info) == SaveDataErrorNotMounted, "getMountInfo unmounted point is NOT_MOUNTED");
    Check(sceSaveDataGetParam(nullptr, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam null point is PARAMETER");
    Check(sceSaveDataGetParam(reinterpret_cast<const SaveDataMountPoint*>(0x10), 1, buf, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam unmapped point is PARAMETER");
    Check(sceSaveDataGetParam(&point, 1, nullptr, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam null buf is PARAMETER");
    Check(sceSaveDataGetParam(&point, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorNotMounted, "getParam unmounted point is NOT_MOUNTED");
    Check(sceSaveDataSetParam(nullptr, 1, buf, sizeof(buf)) == SaveDataErrorParameter, "setParam null point is PARAMETER");
    Check(sceSaveDataSetParam(reinterpret_cast<const SaveDataMountPoint*>(0x10), 1, buf, sizeof(buf)) == SaveDataErrorParameter, "setParam unmapped point is PARAMETER");
    Check(sceSaveDataSetParam(&point, 1, nullptr, sizeof(buf)) == SaveDataErrorParameter, "setParam null buf is PARAMETER");
    Check(sceSaveDataSetParam(&point, 1, buf, sizeof(buf)) == SaveDataErrorNotMounted, "setParam unmounted point is NOT_MOUNTED");
    SaveDataMountPoint unterminatedPoint{};
    std::memset(unterminatedPoint.data, 'a', sizeof(unterminatedPoint.data));
    Check(sceSaveDataUmount2(0, &unterminatedPoint) == SaveDataErrorParameter, "umount2 unterminated point is PARAMETER");
    Check(sceSaveDataLoadIcon(&unterminatedPoint, &icon) == SaveDataErrorParameter, "loadIcon unterminated point is PARAMETER");
    Check(sceSaveDataSaveIcon(&unterminatedPoint, &icon) == SaveDataErrorParameter, "saveIcon unterminated point is PARAMETER");
    Check(sceSaveDataSaveIconByPath(&unterminatedPoint, "test.png") == SaveDataErrorParameter, "saveIconByPath unterminated point is PARAMETER");
    Check(sceSaveDataGetMountInfo(&unterminatedPoint, &info) == SaveDataErrorParameter, "getMountInfo unterminated point is PARAMETER");
    Check(sceSaveDataGetParam(&unterminatedPoint, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam unterminated point is PARAMETER");
    Check(sceSaveDataSetParam(&unterminatedPoint, 1, buf, sizeof(buf)) == SaveDataErrorParameter, "setParam unterminated point is PARAMETER");
    unterminatedPoint.data[sizeof(unterminatedPoint.data) - 1] = '\0';
    Check(sceSaveDataUmount2(0, &unterminatedPoint) == SaveDataErrorNotMounted, "umount2 terminated unmounted point is NOT_MOUNTED");
    Check(sceSaveDataBackup(nullptr) == SaveDataErrorParameter, "backup null backup is PARAMETER");
    Check(sceSaveDataBackup(reinterpret_cast<const SaveDataBackup*>(0x10)) == SaveDataErrorParameter, "backup unmapped backup is PARAMETER");
    SaveDataBackup nullDirBackup{};
    Check(sceSaveDataBackup(&nullDirBackup) == SaveDataErrorParameter, "backup null dir_name is PARAMETER");
    SaveDataBackup unmappedDirBackup{};
    unmappedDirBackup.dir_name = reinterpret_cast<const SceSaveDataDirName*>(0x10);
    Check(sceSaveDataBackup(&unmappedDirBackup) == SaveDataErrorParameter, "backup unmapped dir_name is PARAMETER");
    char unterminatedBackup[sizeof(SceSaveDataDirName::data)];
    std::memset(unterminatedBackup, 'a', sizeof(unterminatedBackup));
    SaveDataBackup unterminatedBackupParam{};
    unterminatedBackupParam.user_id = 0x10000000;
    unterminatedBackupParam.dir_name = reinterpret_cast<const SceSaveDataDirName*>(unterminatedBackup);
    Check(sceSaveDataBackup(&unterminatedBackupParam) == SaveDataErrorParameter, "backup unterminated dir_name is PARAMETER");
    Check(sceSaveDataGetEventResult(nullptr, nullptr) == SaveDataErrorParameter, "getEventResult null event is PARAMETER");
    SaveDataEvent emptyEvent{};
    Check(sceSaveDataGetEventResult(nullptr, &emptyEvent) == SaveDataErrorNotFound, "getEventResult on empty queue returns NOT_FOUND");
    Check(sceSaveDataGetEventResult(&emptyEvent, nullptr) == SaveDataErrorParameter, "getEventResult null result pointer is PARAMETER");
    SceSaveDataDirName validDir{};
    std::snprintf(validDir.data, sizeof(validDir.data), "valid_backup");
    SaveDataBackup validBackup{};
    validBackup.user_id = 0x10000000;
    validBackup.dir_name = &validDir;
    Check(sceSaveDataBackup(&validBackup) == SaveDataErrorNotInitialized, "backup before initialize is NOT_INITIALIZED");
    Check(sceSaveDataGetEventResult(nullptr, &emptyEvent) == SaveDataErrorNotFound, "a backup before initialize posts no event");
    SceSaveDataDirName dirName{};
    std::memcpy(dirName.data, "fresh", sizeof("fresh"));
    SaveDataCheckBackupData check{};
    check.dir_name = &dirName;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorNotInitialized, "checkBackupData before initialize is NOT_INITIALIZED");
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &dirName;
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorNotInitialized, "restoreBackupData before initialize is NOT_INITIALIZED");
    Check(sceSaveDataUmountWithBackup(&point) == SaveDataErrorNotInitialized, "umountWithBackup before initialize is NOT_INITIALIZED");
}

void CheckMountInfoAndParam(const SaveDataMountPoint* point) {
    SaveDataMountInfo info{};
    SaveDataIcon icon{};
    char buf[128]{};
    icon.buf = buf;
    icon.buf_size = sizeof(buf);
    icon.data_size = sizeof(buf);
    char smallBuf[64]{};
    std::size_t gotSize = 0;
    SaveDataMountPoint unmounted{};
    std::memcpy(unmounted.data, "unmounted", sizeof("unmounted"));
    const char newTitle[] = "Mounted Title";
    char readTitle[128]{};
    Check(sceSaveDataUmount2(0, nullptr) == SaveDataErrorParameter, "umount2 null point is PARAMETER");
    Check(sceSaveDataLoadIcon(nullptr, &icon) == SaveDataErrorParameter, "loadIcon null point is PARAMETER");
    Check(sceSaveDataLoadIcon(&unmounted, &icon) == SaveDataErrorNotMounted, "loadIcon unmounted point is NOT_MOUNTED");
    Check(sceSaveDataLoadIcon(&unmounted, nullptr) == SaveDataErrorParameter, "loadIcon null icon is PARAMETER before mount lookup");
    Check(sceSaveDataSaveIcon(nullptr, &icon) == SaveDataErrorParameter, "saveIcon null point is PARAMETER");
    Check(sceSaveDataSaveIcon(&unmounted, &icon) == SaveDataErrorNotMounted, "saveIcon unmounted point is NOT_MOUNTED");
    Check(sceSaveDataSaveIcon(&unmounted, nullptr) == SaveDataErrorParameter, "saveIcon null icon is PARAMETER before mount lookup");
    Check(sceSaveDataSaveIcon(point, &icon) == 0, "saveIcon on mounted save succeeds");
    Check(sceSaveDataLoadIcon(point, &icon) == 0, "loadIcon on mounted save succeeds");
    Check(sceSaveDataSaveIconByPath(point, "icon.png") == SaveDataErrorNotFound, "saveIconByPath with a missing source returns NOT_FOUND");
    Check(sceSaveDataGetMountInfo(nullptr, &info) == SaveDataErrorParameter, "getMountInfo null point is PARAMETER");
    Check(sceSaveDataGetMountInfo(point, nullptr) == SaveDataErrorParameter, "getMountInfo null info is PARAMETER");
    Check(sceSaveDataGetMountInfo(point, reinterpret_cast<SaveDataMountInfo*>(0x10)) == SaveDataErrorParameter, "getMountInfo unwritable info is PARAMETER");
    Check(sceSaveDataGetMountInfo(&unmounted, &info) == SaveDataErrorNotMounted, "getMountInfo unmounted point is NOT_MOUNTED");
    Check(sceSaveDataGetMountInfo(point, &info) == 0, "getMountInfo on mounted save succeeds");
    Check(sceSaveDataGetParam(nullptr, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam null point is PARAMETER");
    Check(sceSaveDataGetParam(point, 1, nullptr, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam null buf is PARAMETER");
    Check(sceSaveDataGetParam(point, 1, reinterpret_cast<void*>(0x10), sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam unwritable buf is PARAMETER");
    Check(sceSaveDataGetParam(point, 1, buf, sizeof(buf), reinterpret_cast<size_t*>(0x10)) == SaveDataErrorParameter, "getParam unwritable got_size is PARAMETER");
    char atomicBuf[sizeof(buf)];
    std::memset(atomicBuf, 'Z', sizeof(atomicBuf));
    Check(sceSaveDataGetParam(point, 1, atomicBuf, sizeof(atomicBuf), reinterpret_cast<size_t*>(0x10)) == SaveDataErrorParameter, "getParam unwritable got_size returns PARAMETER without writing param_buf");
    bool paramUntouched = true;
    for (char byte : atomicBuf) {
        if (byte != 'Z') paramUntouched = false;
    }
    Check(paramUntouched, "getParam unwritable got_size leaves param_buf untouched");
    static const size_t readOnlyGotSize = 7;
    Check(sceSaveDataGetParam(point, 1, atomicBuf, sizeof(atomicBuf), const_cast<size_t*>(&readOnlyGotSize)) == SaveDataErrorParameter, "getParam read-only got_size returns PARAMETER");
    paramUntouched = true;
    for (char byte : atomicBuf) {
        if (byte != 'Z') paramUntouched = false;
    }
    Check(paramUntouched, "getParam read-only got_size leaves param_buf untouched");
    size_t atomicGotSize = 12345;
    Check(sceSaveDataGetParam(point, 1, reinterpret_cast<void*>(0x10), sizeof(buf), &atomicGotSize) == SaveDataErrorParameter && atomicGotSize == 12345, "getParam unwritable buf leaves got_size untouched");
    Check(sceSaveDataGetParam(point, 1, smallBuf, sizeof(smallBuf), &gotSize) == SaveDataErrorParameter, "getParam small buf is PARAMETER");
    Check(sceSaveDataGetParam(&unmounted, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorNotMounted, "getParam unmounted point is NOT_MOUNTED");
    Check(sceSaveDataGetParam(point, 1, buf, sizeof(buf), &gotSize) == 0, "getParam on mounted save succeeds");
    Check(gotSize == sizeof(buf), "getParam reports expected size");
    Check(sceSaveDataGetParam(point, 1, buf, sizeof(buf), nullptr) == 0, "getParam with null got_size on mounted save succeeds");
    Check(sceSaveDataSetParam(nullptr, 1, newTitle, sizeof(newTitle)) == SaveDataErrorParameter, "setParam null point is PARAMETER");
    Check(sceSaveDataSetParam(point, 1, nullptr, sizeof(newTitle)) == SaveDataErrorParameter, "setParam null buf is PARAMETER");
    Check(sceSaveDataSetParam(point, 1, reinterpret_cast<const void*>(0x10), sizeof(newTitle)) == SaveDataErrorParameter, "setParam unreadable buf is PARAMETER");
    Check(sceSaveDataSetParam(point, 999, newTitle, sizeof(newTitle)) == SaveDataErrorParameter, "setParam invalid type is PARAMETER");
    Check(sceSaveDataSetParam(point, 1, newTitle, 0) == SaveDataErrorParameter, "setParam zero size is PARAMETER");
    Check(sceSaveDataSetParam(point, 4, smallBuf, 1) == SaveDataErrorParameter, "setParam short user param is PARAMETER");
    Check(sceSaveDataSetParam(&unmounted, 1, newTitle, sizeof(newTitle)) == SaveDataErrorNotMounted, "setParam unmounted point is NOT_MOUNTED");
    Check(sceSaveDataSetParam(point, 1, newTitle, sizeof(newTitle)) == 0, "setParam on mounted save succeeds");
    Check(sceSaveDataGetParam(point, 1, readTitle, sizeof(readTitle), &gotSize) == 0, "getParam reads back set title");
    Check(std::strcmp(readTitle, newTitle) == 0, "readTitle matches newTitle");
    SaveDataMountPoint unterminatedMounted{};
    std::memset(unterminatedMounted.data, 'a', sizeof(unterminatedMounted.data));
    Check(sceSaveDataUmount2(0, &unterminatedMounted) == SaveDataErrorParameter, "umount2 unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataLoadIcon(&unterminatedMounted, &icon) == SaveDataErrorParameter, "loadIcon unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataSaveIcon(&unterminatedMounted, &icon) == SaveDataErrorParameter, "saveIcon unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataSaveIconByPath(&unterminatedMounted, "icon.png") == SaveDataErrorParameter, "saveIconByPath unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataGetMountInfo(&unterminatedMounted, &info) == SaveDataErrorParameter, "getMountInfo unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataGetParam(&unterminatedMounted, 1, buf, sizeof(buf), &gotSize) == SaveDataErrorParameter, "getParam unterminated point is PARAMETER on mounted save");
    Check(sceSaveDataSetParam(&unterminatedMounted, 1, newTitle, sizeof(newTitle)) == SaveDataErrorParameter, "setParam unterminated point is PARAMETER on mounted save");
    std::uint32_t mounted = 0x5a5a5a5a;
    Check(sceSaveDataGetMountedSaveDataCount(0, &mounted) == 0 && mounted >= 1, "mounted count reports an open save");
}

void MountAndCheck(const char* name, std::uint32_t mode, std::uint32_t expectedStatus, const std::string& what) {
    SceSaveDataDirName dirName{};
    std::memcpy(dirName.data, name, std::strlen(name) + 1);
    SaveDataMount3 mount{};
    mount.dir_name = &dirName;
    mount.mount_mode = mode;
    SaveDataMountResult result{};
    const int code = sceSaveDataMount3(&mount, &result);
    Check(code == 0, what + ": mounts");
    if (code != 0) return;
    Check(result.mount_status == expectedStatus, what + ": status is " + std::to_string(result.mount_status) + ", expected " + std::to_string(expectedStatus));
    CheckMountInfoAndParam(&result.mount_point);
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, what + ": unmounts");
}

void CheckFailedMountKeepsResult() {
    SceSaveDataDirName held{};
    std::memcpy(held.data, "held", sizeof("held"));
    SaveDataMount3 mount{};
    mount.dir_name = &held;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult result{};
    Check(sceSaveDataMount3(&mount, &result) == 0, "first mount of a save");
    const SaveDataMountResult mounted = result;
    Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorBusy, "second mount of a mounted save is BUSY");
    Check(std::memcmp(&result, &mounted, sizeof(result)) == 0, "a BUSY mount leaves the result as it was");
    SceSaveDataDirName absent{};
    std::memcpy(absent.data, "absent", sizeof("absent"));
    mount.dir_name = &absent;
    mount.mount_mode = MountReadWrite;
    Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorNotFound, "open of a missing save is NOT_FOUND");
    Check(std::memcmp(&result, &mounted, sizeof(result)) == 0, "a NOT_FOUND mount leaves the result as it was");
    MountAndCheck("new-create", MountReadWrite | MountCreate, 1u, "CREATE while another save is mounted");
    MountAndCheck("new-create2", MountReadWrite | MountCreate2, 1u, "CREATE2 while another save is mounted");
    Check(std::filesystem::remove(std::filesystem::path("_sd") / "held"), "the mounted backing directory is removed");
    mount.dir_name = &held;
    Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorBusy, "the same name remains BUSY after its backing directory disappears");
    Check(std::memcmp(&result, &mounted, sizeof(result)) == 0, "a missing backing directory leaves the BUSY result unchanged");
    MountAndCheck("made", MountReadWrite, 0u, "open of another save while a mounted backing directory is missing");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "the kept mount point unmounts the save");
}

void CheckEquivalentMounts() {
    SceSaveDataDirName original{};
    std::memcpy(original.data, "identity", sizeof("identity"));
    SaveDataMount3 mount{};
    mount.dir_name = &original;
    mount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult first{};
    Check(sceSaveDataMount3(&mount, &first) == 0, "original save mounts");

    const auto originalPath = std::filesystem::path("_sd") / "identity";
    std::error_code error;
    const auto casePath = std::filesystem::path("_sd") / "IDENTITY";
    const bool caseAlias = std::filesystem::exists(casePath) && std::filesystem::equivalent(originalPath, casePath, error);
    Check(!error || error == std::errc::no_such_file_or_directory, "case-alias identity check succeeds");
#ifdef _WIN32
    error.clear();
    if (!CreateSymbolicLinkW((std::filesystem::path("_sd") / "linked").c_str(), L"identity",
            SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
        error = std::error_code(GetLastError(), std::system_category());
    }
#else
    std::filesystem::create_directory_symlink("identity", std::filesystem::path("_sd") / "linked", error);
#endif
    const bool symlinkAlias = !error;
    Check(caseAlias || symlinkAlias, "a host alias is available to check mount identity");

    const auto checkAlias = [&](const char* name) {
        SceSaveDataDirName alias{};
        std::memcpy(alias.data, name, std::strlen(name) + 1);
        mount.dir_name = &alias;
        mount.mount_mode = MountReadWrite;
        SaveDataMountResult result;
        std::memset(&result, 0xCD, sizeof(result));
        const SaveDataMountResult before = result;
        Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorBusy, std::string(name) + " cannot mount the same directory twice");
        Check(std::memcmp(&result, &before, sizeof(result)) == 0, std::string(name) + " leaves the result unchanged");
    };
    if (caseAlias) checkAlias("IDENTITY");
    if (symlinkAlias) checkAlias("linked");

    Check(sceSaveDataUmount2(0, &first.mount_point) == 0, "original save unmounts");
    if (caseAlias) MountAndCheck("IDENTITY", MountReadWrite, 0u, "case alias after unmount");
    if (symlinkAlias) {
        MountAndCheck("linked", MountReadWrite, 0u, "symlink alias after unmount");
#ifdef _WIN32
        error.clear();
        if (!RemoveDirectoryW((std::filesystem::path("_sd") / "linked").c_str())) error = std::error_code(GetLastError(), std::system_category());
#else
        std::filesystem::remove(std::filesystem::path("_sd") / "linked", error);
#endif
        Check(!error, "symlink alias is removed");
    }
}

std::set<std::filesystem::path> Tree() {
    std::set<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(std::filesystem::current_path())) paths.insert(entry.path());
    return paths;
}

void CheckInvalidNameIsRejected(const char* data, std::size_t size, const std::string& label) {
    for (const std::uint32_t mode : {MountReadWrite | MountCreate2, MountReadWrite | MountCreate, MountReadWrite}) {
        SceSaveDataDirName dirName{};
        std::memcpy(dirName.data, data, size);
        SaveDataMount3 mount{};
        mount.dir_name = &dirName;
        mount.mount_mode = mode;
        SaveDataMountResult result;
        std::memset(&result, 0xCD, sizeof(result));
        const SaveDataMountResult before = result;
        const std::string what = label + " with mount mode " + std::to_string(mode);
        Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorParameter, what + " is a parameter error");
        Check(std::memcmp(&result, &before, sizeof(result)) == 0, what + " leaves the result as it was");
    }
}

void CheckInvalidNamesAreRejected() {
    const auto before = Tree();
    for (const char* invalid : {"", ".", "..", "a/b", "a\\b", "c:d"}) {
        CheckInvalidNameIsRejected(invalid, std::strlen(invalid) + 1, std::string("\"") + invalid + "\"");
    }
    char unterminated[sizeof(SceSaveDataDirName::data)];
    std::memset(unterminated, 'a', sizeof(unterminated));
    CheckInvalidNameIsRejected(unterminated, sizeof(unterminated), "an unterminated name");
    Check(Tree() == before, "rejected names create nothing");
    MountAndCheck("after", MountReadWrite | MountCreate2, 1u, "CREATE2 after the rejected names");
}

void WriteText(const std::filesystem::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    Check(static_cast<bool>(file), "writes " + path.string());
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

bool MountSave(SceSaveDataDirName* dirName, std::uint32_t mode, SaveDataMountResult* result) {
    SaveDataMount3 mount{};
    mount.user_id = 7;
    mount.dir_name = dirName;
    mount.mount_mode = mode;
    return sceSaveDataMount3(&mount, result) == 0;
}

std::map<std::string, std::string> Snapshot(const std::filesystem::path& save) {
    std::map<std::string, std::string> files;
    for (const char* side : {".param", ".blocks"}) {
        std::filesystem::path path = save;
        path += side;
        if (std::filesystem::exists(path)) files[side] = ReadText(path);
    }
    if (!std::filesystem::is_directory(save)) return files;
    files["/"] = "";
    for (const auto& entry : std::filesystem::recursive_directory_iterator(save)) {
        const std::string relative = std::filesystem::relative(entry.path(), save).generic_string();
        if (entry.is_directory()) {
            files[relative + "/"] = "";
        } else {
            files[relative] = ReadText(entry.path());
        }
    }
    return files;
}

int UmountWithBackup(const std::string& name, const SaveDataMountPoint* point) {
    Check(sceSaveDataUmountWithBackup(point) == 0, name + " unmounts with a backup");
    SaveDataEvent event{};
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0, name + "'s backup posts an event");
    return event.error_code;
}

int BackUp(SceSaveDataDirName* dirName, const std::string& data, const char* title) {
    const std::string name = dirName->data;
    SaveDataMountResult mounted{};
    if (!MountSave(dirName, MountReadWrite | MountCreate2, &mounted)) {
        Check(false, name + " mounts to be backed up");
        return SaveDataErrorNotMounted;
    }
    WriteText(std::filesystem::path("_sd") / name / "data.bin", data);
    Check(sceSaveDataSetParam(&mounted.mount_point, 1, title, std::strlen(title) + 1) == 0, name + " takes the title " + title);
    return UmountWithBackup(name, &mounted.mount_point);
}

int RemountWithBackup(SceSaveDataDirName* dirName) {
    const std::string name = dirName->data;
    SaveDataMountResult mounted{};
    if (!MountSave(dirName, MountReadWrite, &mounted)) {
        Check(false, name + " mounts to be backed up again");
        return SaveDataErrorNotMounted;
    }
    return UmountWithBackup(name, &mounted.mount_point);
}

void CheckExplicitBackup() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "explicit", sizeof("explicit"));
    SaveDataBackup backup{};
    backup.user_id = 7;
    backup.dir_name = &name;
    SaveDataEvent event{};
    Check(sceSaveDataBackup(&backup) == 0, "a missing save backup request is accepted");
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.type == 2 && event.error_code == SaveDataErrorInternal, "a missing save fails in the backup completion");

    SaveDataMountResult mounted{};
    if (!MountSave(&name, MountReadWrite | MountCreate, &mounted)) {
        Check(false, "the explicit backup save mounts");
        return;
    }
    const auto live = std::filesystem::path("_sd") / name.data;
    const auto data = live / "data.bin";
    WriteText(data, "original");
    const char title[] = "Original title";
    Check(sceSaveDataSetParam(&mounted.mount_point, 1, title, sizeof(title)) == 0, "the explicit backup save takes a title");
    Check(sceSaveDataBackup(&backup) == SaveDataErrorBusy, "backup of a mounted save is BUSY");
    Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, "a rejected backup posts no event");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the explicit backup save unmounts normally");
    const auto original = Snapshot(live);

    SceSaveDataTitleId otherTitle{};
    std::memcpy(otherTitle.data, "PPSA99999", sizeof("PPSA99999"));
    backup.title_id = &otherTitle;
    Check(sceSaveDataBackup(&backup) == SaveDataErrorNotFound, "backup for another title is NOT_FOUND");
    backup.title_id = reinterpret_cast<const SceSaveDataTitleId*>(0x10);
    Check(sceSaveDataBackup(&backup) == SaveDataErrorParameter, "backup with an unmapped title pointer is PARAMETER");
    backup.title_id = nullptr;
    Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, "rejected title IDs post no event");

    Check(sceSaveDataBackup(&backup) == 0, "backup of an unmounted save is accepted");
    Check(sceSaveDataGetEventResult(nullptr, reinterpret_cast<SaveDataEvent*>(0x10)) == SaveDataErrorParameter, "getEventResult unwritable event is PARAMETER");
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.type == 2 && event.error_code == 0, "the backup posts a successful completion");
    Check(event.user_id == 7 && std::strcmp(event.dir_name.data, name.data) == 0, "the backup event names the user and save");
    Check(std::strcmp(event.title_id.data, "PPSA00000") == 0, "backup without a title ID reports the running title");
    Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, "the backup completion is polled once");

    SaveDataParam param{};
    SaveDataCheckBackupData check{};
    check.dir_name = &name;
    check.param = &param;
    Check(sceSaveDataCheckBackupData(&check) == 0 && std::strcmp(param.title, title) == 0, "the explicit backup stores the save metadata");
    WriteText(data, "modified");
    WriteText(live / "added.bin", "added after backup");
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "the explicit backup can be restored");
    Check(Snapshot(live) == original, "restoring the explicit backup restores the original files and metadata");
}

void CheckReadOnlyFiles() {
    SceSaveDataDirName name{"file-access"};
    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountReadWrite | MountCreate2, &mounted), "create the file access fixture");
    const auto live = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    WriteText(live / "progress", "saved");
    std::filesystem::create_directory(live / "empty");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "release the writable mount");
    const auto before = Snapshot(live);
    Check(MountSave(&name, 1, &mounted), "open the existing save read-only");
    const std::string root = mounted.mount_point.data;
    const auto file = root + "/progress";
#ifdef _WIN32
    const auto folded = live.parent_path() / "FILE-ACCESS";
    std::error_code caseError;
    if (std::filesystem::equivalent(folded, live, caseError))
        Check(ReadOnlyMountPath_nid_no_patch(folded / "progress"), "Windows save name casing preserves mount access");
#endif
    const auto other = root + "/other";
    const auto folder = root + "/empty";
    const int fd = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY, 0);
    char bytes[5]{};
    Check(fd >= 0 && sceKernelRead(fd, bytes, sizeof(bytes)) == 5 && std::memcmp(bytes, "saved", 5) == 0, "read the save through the kernel");
    if (fd >= 0) {
        Check(sceKernelFchmod(fd, 0600) == SCE_KERNEL_ERROR_EROFS, "reject descriptor mode changes");
        Check(sceKernelFutimes(fd, nullptr) == SCE_KERNEL_ERROR_EROFS, "reject descriptor timestamp changes");
        Check(sceKernelFtruncate(fd, 0) == SCE_KERNEL_ERROR_EROFS, "reject descriptor truncation");
        sceKernelClose(fd);
    }
    const int existing = sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDONLY | SCE_KERNEL_O_CREAT, 0600);
    Check(existing >= 0, "read an existing save with O_CREAT");
    if (existing >= 0) sceKernelClose(existing);
    Check(sceKernelOpen(file.c_str(), SCE_KERNEL_O_CREAT | SCE_KERNEL_O_EXCL, 0600) == SCE_KERNEL_ERROR_EEXIST, "exclusive creation finds the existing file");
    Check(sceKernelOpen(other.c_str(), SCE_KERNEL_O_RDWR, 0) == SCE_KERNEL_ERROR_ENOENT, "missing read-write open reports ENOENT");
    Check(sceKernelMkdir(folder.c_str(), 0700) == SCE_KERNEL_ERROR_EEXIST, "mkdir finds the existing directory");
    Check(sceKernelTruncate_nid_postfix(other.c_str(), 0) == SCE_KERNEL_ERROR_ENOENT, "missing truncate reports ENOENT");
    Check(!fopen_nid_postfix(other.c_str(), "r+b") && *__error_nid_postfix() == 2, "missing update stream reports ENOENT");
    Check(access_nid_postfix(other.c_str(), 2) == -1 && *__error_nid_postfix() == 2, "missing write access reports ENOENT");
    Check(sceKernelUnlink(other.c_str()) == SCE_KERNEL_ERROR_ENOENT, "missing unlink reports ENOENT");
    Check(sceKernelRmdir(other.c_str()) == SCE_KERNEL_ERROR_ENOENT, "missing rmdir reports ENOENT");
    Check(sceKernelRename(other.c_str(), file.c_str()) == SCE_KERNEL_ERROR_ENOENT, "missing rename source reports ENOENT");
    Check(sceKernelChmod_nid_postfix(other.c_str(), 0600) == SCE_KERNEL_ERROR_ENOENT, "missing chmod reports ENOENT");
    Check(sceKernelUtimes_nid_postfix(other.c_str(), nullptr) == SCE_KERNEL_ERROR_ENOENT, "missing utimes reports ENOENT");
    auto* reader = fopen_nid_postfix(file.c_str(), "rb");
    Check(reader != nullptr, "open a read-only stream");
    if (reader) {
        const int streamFd = fileno_nid_postfix(reader);
        Check(sceKernelFchmod(streamFd, 0600) == SCE_KERNEL_ERROR_EROFS, "stream descriptor retains the mount mode");
        Check(sceKernelFutimes(streamFd, nullptr) == SCE_KERNEL_ERROR_EROFS, "stream descriptor cannot update timestamps");
        fclose_nid_postfix(reader);
    }
    const auto reject = [](int result, const char* message) {
        if (result >= 0) sceKernelClose(result);
        Check(result == SCE_KERNEL_ERROR_EROFS, message);
    };
    reject(sceKernelOpen(file.c_str(), SCE_KERNEL_O_RDWR, 0), "reject read-write open");
    reject(sceKernelOpen(file.c_str(), SCE_KERNEL_O_TRUNC, 0), "reject truncate with read access");
    reject(sceKernelOpen(other.c_str(), SCE_KERNEL_O_CREAT | SCE_KERNEL_O_WRONLY, 0600), "reject file creation");
    Check(sceKernelTruncate_nid_postfix(file.c_str(), 1) == SCE_KERNEL_ERROR_EROFS, "reject path truncation");
    Check(sceKernelMkdir((root + "/new").c_str(), 0700) == SCE_KERNEL_ERROR_EROFS, "reject mkdir");
    Check(sceKernelRmdir(folder.c_str()) == SCE_KERNEL_ERROR_EROFS, "reject rmdir");
    Check(sceKernelRename(file.c_str(), other.c_str()) == SCE_KERNEL_ERROR_EROFS, "reject rename out of a read-only file");
    Check(sceKernelUtimes_nid_postfix(file.c_str(), nullptr) == SCE_KERNEL_ERROR_EROFS, "reject timestamp changes");
    Check(sceKernelChmod_nid_postfix(file.c_str(), 0600) == SCE_KERNEL_ERROR_EROFS, "reject mode changes");
    Check(link_nid_postfix(file.c_str(), other.c_str()) == -1 && *__error_nid_postfix() == 30, "reject hard link creation");
    Check(sceKernelUnlink(file.c_str()) == SCE_KERNEL_ERROR_EROFS, "reject unlink");
    Check(access_nid_postfix(file.c_str(), 2) == -1 && *__error_nid_postfix() == 30, "report read-only write access");
    auto* stream = fopen_nid_postfix(file.c_str(), "wb");
    Check(stream == nullptr && *__error_nid_postfix() == 30, "reject a writable stream");
    if (stream) fclose_nid_postfix(stream);
    Check(remove_nid_postfix(file.c_str()) == -1 && *__error_nid_postfix() == 30, "reject remove");
    const int dir = sceKernelOpen(root.c_str(), SCE_KERNEL_O_DIRECTORY, 0);
    Check(dir >= 0, "open a read-only save directory");
    if (dir >= 0) {
        const int opened = openat_nid_postfix(dir, "progress", SCE_KERNEL_O_WRONLY);
        Check(opened == -1 && *__error_nid_postfix() == 30, "reject relative open for writing");
        if (opened >= 0) sceKernelClose(opened);
        Check(mkdirat_nid_postfix(dir, "sub", 0700) == -1 && *__error_nid_postfix() == 30, "reject relative mkdir");
        Check(unlinkat_nid_postfix(dir, "progress", 0) == -1 && *__error_nid_postfix() == 30, "reject relative unlink");
        Check(renameat_nid_postfix(dir, "progress", dir, "renamed") == -1 && *__error_nid_postfix() == 30, "reject relative rename");
        Check(fchmodat_nid_postfix(dir, "progress", 0600, 0) == -1 && *__error_nid_postfix() == 30, "reject relative chmod");
        Check(symlinkat_nid_postfix("progress", dir, "pointer") == -1 && *__error_nid_postfix() == 30, "reject relative symbolic link creation");
        Check(mkdirat_nid_postfix(dir, "empty", 0700) == -1 && *__error_nid_postfix() == 17, "relative mkdir reports EEXIST");
    }
    SceSaveDataDirName sibling{"file-access-more"};
    SaveDataMountResult second{};
    Check(MountSave(&sibling, MountReadWrite | MountCreate2, &second), "open a writable sibling");
    const auto source = std::string(second.mount_point.data) + "/source";
    const auto siblingFile = ResolveDiskPath_nid_no_patch(source.c_str());
    WriteText(siblingFile, "other");
    Check(sceKernelRename(source.c_str(), file.c_str()) == SCE_KERNEL_ERROR_EROFS, "reject rename into a read-only save");
    Check(ReadText(siblingFile) == "other", "the rename leaves the source in place");
    Check(sceKernelUnlink(source.c_str()) == 0, "a sibling with a common prefix is writable");
    Check(sceSaveDataUmount2(0, &second.mount_point) == 0, "release the sibling");
    Check(Snapshot(live) == before, "the live files and directories are unchanged");
    Check(sceSaveDataPrepare(&mounted.mount_point, nullptr) == 0, "prepare a writable working copy");
    if (dir >= 0) {
        Check(unlinkat_nid_postfix(dir, "progress", 0) == -1 && *__error_nid_postfix() == 30, "the original directory remains read-only after prepare");
        sceKernelClose(dir);
    }
    stream = fopen_nid_postfix(file.c_str(), "wb");
    Check(stream != nullptr, "allow a stream on the working copy");
    if (stream) fclose_nid_postfix(stream);
    Check(sceSaveDataUmount2(2, &mounted.mount_point) == 0 && Snapshot(live) == before, "discard the working copy");
    Check(MountSave(&name, 1, &mounted), "remount without preparing");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "release an unprepared read-only mount");
    Check(MountSave(&name, MountReadWrite, &mounted), "reuse the slot for writing");
    const int writer = sceKernelOpen((std::string(mounted.mount_point.data) + "/progress").c_str(), SCE_KERNEL_O_WRONLY, 0);
    Check(writer >= 0, "a writable remount accepts writes");
    if (writer >= 0) sceKernelClose(writer);
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "release the file access fixture");
}

void CheckPlayerSlots() {
    constexpr int first = 0x10000000;
    constexpr int second = first + 1;
    SceSaveDataDirName name{"shared-slot"};
    const auto search = [&](int user, const char* expected) {
        SaveDataDirNameSearchCond cond{};
        cond.user_id = user;
        cond.dir_name = &name;
        SceSaveDataDirName found{};
        SaveDataParam param{};
        SaveDataDirNameSearchResult result{};
        result.dir_names = &found;
        result.dir_names_num = 1;
        result.params = &param;
        Check(sceSaveDataDirNameSearch(&cond, &result) == 0, "search a player's slots");
        if (!expected) Check(result.hit_num == 0, "the other player's slot is absent");
        else Check(result.hit_num == 1 && result.set_num == 1 && std::strcmp(found.data, name.data) == 0 &&
                   std::strcmp(param.title, expected) == 0, "each player sees their own slot and metadata");
    };
    for (int user : {first, second}) {
        search(user, nullptr);
        SaveDataMount3 mount{};
        mount.user_id = user;
        mount.dir_name = &name;
        mount.mount_mode = MountReadWrite | MountCreate2;
        mount.blocks = 96;
        SaveDataMountResult result{};
        if (sceSaveDataMount3(&mount, &result) != 0) {
            Check(false, "create a player slot");
            return;
        }
        Check(result.mount_status == 1, "same slot name starts a new save for each player");
        const char* title = user == first ? "one" : "two";
        Check(sceSaveDataSetParam(&result.mount_point, 1, title, 4) == 0, "write player metadata");
        Check(sceSaveDataUmountWithBackup(&result.mount_point) == 0, "back up the player's slot");
        SaveDataEvent event{};
        Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.error_code == 0 && event.user_id == user &&
              std::strcmp(event.dir_name.data, name.data) == 0, "the backup event keeps the original slot name");
    }
    search(first, "one");
    search(second, "two");
    SaveDataDelete del{};
    del.user_id = second;
    del.dir_name = &name;
    Check(sceSaveDataDelete(&del) == 0, "delete the second player's slot");
    search(second, nullptr);
    SaveDataRestoreBackupData restore{};
    restore.user_id = first;
    restore.dir_name = &name;
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "the first player's backup survives");
    search(first, "one");
    del.user_id = first;
    Check(sceSaveDataDelete(&del) == 0, "remove the first player's slot");
}

void CheckBackups() {
    const auto paramJson = ResolvePath_nid_no_patch("/app0/sce_sys/param.json");
    std::filesystem::create_directories(paramJson.parent_path());
    WriteText(paramJson, "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}");
    SceSaveDataDirName kept{};
    std::memcpy(kept.data, "kept", sizeof("kept"));
    SceSaveDataDirName fresh{};
    std::memcpy(fresh.data, "fresh", sizeof("fresh"));
    SaveDataCheckBackupData check{};
    SaveDataRestoreBackupData restore{};
    Check(sceSaveDataCheckBackupData(nullptr) == SaveDataErrorParameter, "checkBackupData null block is PARAMETER");
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorParameter, "checkBackupData null dir_name is PARAMETER");
    Check(sceSaveDataRestoreBackupData(nullptr) == SaveDataErrorParameter, "restoreBackupData null block is PARAMETER");
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorParameter, "restoreBackupData null dir_name is PARAMETER");
    Check(sceSaveDataUmountWithBackup(nullptr) == SaveDataErrorParameter, "umountWithBackup null point is PARAMETER");
    Check(sceSaveDataUmountWithBackup(reinterpret_cast<const SaveDataMountPoint*>(0x10)) == SaveDataErrorParameter, "umountWithBackup unmapped point is PARAMETER");
    check.dir_name = &fresh;
    restore.dir_name = &fresh;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorNotFound, "checkBackupData without a backup is NOT_FOUND");
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorNotFound, "restoreBackupData without a backup is NOT_FOUND");

    const char* const invalidNames[] = {
        ".",
        "..",
        "../traversal",
        "..\\traversal",
        "/absolute",
        "\\absolute",
        "dir/slash",
        "dir\\backslash",
        "c:colon",
        ":colon"
    };
    for (const auto* invalidName : invalidNames) {
        SceSaveDataDirName invalidDir{};
        std::strncpy(invalidDir.data, invalidName, sizeof(invalidDir.data) - 1);
        check.dir_name = &invalidDir;
        restore.dir_name = &invalidDir;
        Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorParameter, "checkBackupData invalid dir_name is PARAMETER");
        Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorParameter, "restoreBackupData invalid dir_name is PARAMETER");
    }

    SaveDataMountResult mounted{};
    Check(MountSave(&kept, MountReadWrite | MountCreate2, &mounted), "the backed-up save mounts");
    const auto data = std::filesystem::path("_sd") / "kept" / "data.bin";
    WriteText(data, "first");
    const char backedUpTitle[] = "Backed Up";
    Check(sceSaveDataSetParam(&mounted.mount_point, 1, backedUpTitle, sizeof(backedUpTitle)) == 0, "the backed-up save takes a title");
    check.dir_name = &kept;
    restore.dir_name = &kept;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorBusy, "checkBackupData of a mounted save is BUSY");
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorBusy, "restoreBackupData of a mounted save is BUSY");
    SaveDataMountPoint unterminatedPoint{};
    std::memset(unterminatedPoint.data, 'a', sizeof(unterminatedPoint.data));
    Check(sceSaveDataUmountWithBackup(&unterminatedPoint) == SaveDataErrorParameter, "umountWithBackup unterminated point is PARAMETER");
    SaveDataMountInfo info{};
    Check(sceSaveDataGetMountInfo(&mounted.mount_point, &info) == 0, "umountWithBackup of an unterminated point keeps the save mounted");
    Check(sceSaveDataUmountWithBackup(&mounted.mount_point) == 0, "umountWithBackup succeeds");
    Check(sceSaveDataGetMountInfo(&mounted.mount_point, &info) == SaveDataErrorNotMounted, "umountWithBackup unmounts the save");

    SaveDataEvent event{};
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0, "umountWithBackup posts an event");
    Check(event.type == 1, "the event is UMOUNT_BACKUP, got type " + std::to_string(event.type));
    Check(event.error_code == 0, "the backup succeeded, error " + std::to_string(event.error_code));
    Check(event.user_id == 7, "the event names the mounting user");
    Check(std::strncmp(event.title_id.data, "PPSA00000", sizeof(event.title_id.data)) == 0, "the event names the running title");
    Check(std::strncmp(event.dir_name.data, "kept", sizeof(event.dir_name.data)) == 0, "the event names the save");

    SaveDataParam param{};
    check.param = &param;
    Check(sceSaveDataCheckBackupData(&check) == 0, "checkBackupData finds the backup");
    Check(std::strcmp(param.title, backedUpTitle) == 0, "checkBackupData fills param from the backup");
    SceSaveDataTitleId running{};
    std::memcpy(running.data, "PPSA00000", sizeof("PPSA00000"));
    check.title_id = &running;
    Check(sceSaveDataCheckBackupData(&check) == 0, "checkBackupData with the running title's id finds the backup");
    SceSaveDataTitleId badTitleId{};
    std::strncpy(badTitleId.data, "CUSA99999", sizeof(badTitleId.data) - 1);
    check.title_id = &badTitleId;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorNotFound, "checkBackupData bad title_id is NOT_FOUND");
    check.title_id = nullptr;

    WriteText(data, "second");
    WriteText(std::filesystem::path("_sd") / "kept" / "added.bin", "added");
    Check(MountSave(&kept, MountReadWrite, &mounted), "the save mounts again after the backup");
    const char changedTitle[] = "Changed";
    Check(sceSaveDataSetParam(&mounted.mount_point, 1, changedTitle, sizeof(changedTitle)) == 0, "the title changes after the backup");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the changed save unmounts");
    restore.title_id = &badTitleId;
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorNotFound, "restoreBackupData bad title_id is NOT_FOUND");
    restore.title_id = nullptr;
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "restoreBackupData succeeds");
    Check(ReadText(data) == "first", "restoreBackupData puts back a file changed after the backup");
    Check(!std::filesystem::exists(std::filesystem::path("_sd") / "kept" / "added.bin"), "restoreBackupData removes a file added after the backup");
    char title[128]{};
    Check(MountSave(&kept, MountReadWrite, &mounted), "the restored save mounts");
    Check(sceSaveDataGetParam(&mounted.mount_point, 1, title, sizeof(title), nullptr) == 0 && std::strcmp(title, backedUpTitle) == 0, "restoreBackupData puts back the backed-up title");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the restored save unmounts");
    SaveDataDelete del{};
    del.dir_name = &kept;
    Check(sceSaveDataDelete(&del) == 0, "the backed-up save is deleted");
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorNotFound, "deleting a save deletes its backup");
}

const char* failingStep = nullptr;
int failingCall = 0;
int stepCalls = 0;

bool FailingStep(const char* step, const char*) {
    if (failingStep == nullptr || std::strcmp(step, failingStep) != 0) return true;
    return ++stepCalls != failingCall;
}

void FailStep(const char* step, int call) {
    failingStep = step;
    failingCall = call;
    stepCalls = 0;
    SaveDataSetFileStepHook_nid_no_patch(FailingStep);
}

void ClearFailingStep() {
    SaveDataSetFileStepHook_nid_no_patch(nullptr);
    failingStep = nullptr;
}

struct FailedStep {
    const char* step;
    int call;
};

bool LeavesCopies(const std::string& name) {
    for (const char* root : {"_sd_backup_tmp", "_sd_backup_old"}) {
        if (std::filesystem::exists(std::filesystem::path(root) / name)) return true;
    }
    if (!std::filesystem::exists("_sd_transaction")) return false;
    for (const auto& entry : std::filesystem::directory_iterator("_sd_transaction")) {
        if (entry.is_directory()) return true;
    }
    return false;
}

template <typename Damage>
void CheckCorruptBackup(const std::string& label, Damage damage) {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "corrupt", sizeof("corrupt"));
    Check(BackUp(&name, "backed up", "Corrupt") == 0, label + ": the save is backed up");
    WriteText(std::filesystem::path("_sd") / "corrupt" / "data.bin", "live");
    damage(std::filesystem::path("_sd_backup") / "corrupt");
    const auto live = std::filesystem::path("_sd") / "corrupt";
    const auto before = Snapshot(live);
    SaveDataCheckBackupData check{};
    check.dir_name = &name;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorInternal, label + ": checkBackupData without param is INTERNAL");
    SaveDataParam param;
    std::memset(&param, 0xA5, sizeof(param));
    const SaveDataParam untouched = param;
    check.param = &param;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorInternal, label + ": checkBackupData with param is INTERNAL");
    Check(std::memcmp(&param, &untouched, sizeof(param)) == 0, label + ": checkBackupData leaves param as it was");
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorInternal, label + ": restoreBackupData is INTERNAL");
    Check(Snapshot(live) == before, label + ": restoreBackupData leaves the save byte for byte");
}

void CheckCorruptBackups() {
    CheckCorruptBackup("a backup without its .param", [](const std::filesystem::path& entry) { std::filesystem::remove(entry / "save.param"); });
    CheckCorruptBackup("an empty backup directory", [](const std::filesystem::path& entry) {
        std::filesystem::remove_all(entry);
        std::filesystem::create_directory(entry);
    });
    CheckCorruptBackup("a backup with a short .param", [](const std::filesystem::path& entry) {
        const std::string bytes = ReadText(entry / "save.param");
        WriteText(entry / "save.param", bytes.substr(0, bytes.size() - 1));
    });
    CheckCorruptBackup("a backup with a long .param", [](const std::filesystem::path& entry) { WriteText(entry / "save.param", ReadText(entry / "save.param") + "x"); });
}

void CheckStagedRestore() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "staged", sizeof("staged"));
    const auto live = std::filesystem::path("_sd") / "staged";
    std::filesystem::create_directories(live / "sub");
    WriteText(live / "sub" / "deep.bin", "deep");
    WriteText(std::filesystem::path("_sd") / "staged.blocks", "96");
    Check(BackUp(&name, "backed up", "Staged") == 0, "the staged save is backed up");
    const auto backup = Snapshot(std::filesystem::path("_sd_backup") / "staged" / "save");
    WriteText(live / "data.bin", "live");
    WriteText(live / "added.bin", "added");
    WriteText(std::filesystem::path("_sd") / "staged.blocks", "128");
    const auto before = Snapshot(live);
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    const FailedStep failures[] = {{"transaction.copy", 1}, {"transaction.copy", 3}, {"transaction.copy", 6}, {"transaction.aside", 1}, {"transaction.aside", 2}, {"transaction.place", 1}, {"transaction.place", 3}};
    for (const FailedStep& failure : failures) {
        const std::string what = std::string("a restore whose ") + failure.step + " step " + std::to_string(failure.call) + " fails";
        FailStep(failure.step, failure.call);
        Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorInternal, what + " is INTERNAL");
        ClearFailingStep();
        Check(Snapshot(live) == before, what + " leaves the save as it was");
        Check(!LeavesCopies("staged"), what + " leaves no staged or old copy");
    }
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "a restore with no failing step succeeds");
    Check(Snapshot(live) == backup, "the restored save matches its backup byte for byte");
    Check(!LeavesCopies("staged"), "a restore leaves no staged or old copy");
    std::filesystem::remove_all(live);
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorInternal, "a restore into a missing save directory is INTERNAL");
    SaveDataCheckBackupData check{};
    check.dir_name = &name;
    Check(sceSaveDataCheckBackupData(&check) == 0, "the backup outlives a restore into a missing save directory");
}

void CheckBackupSwap() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "rotated", sizeof("rotated"));
    const auto backup = std::filesystem::path("_sd_backup") / "rotated" / "save";
    SaveDataParam param{};
    SaveDataCheckBackupData check{};
    check.dir_name = &name;
    check.param = &param;
    const char* titles[] = {"First", "Second", "Third"};
    for (int i = 0; i < 3; ++i) {
        const std::string what = "backup " + std::to_string(i + 1) + " of three";
        const std::string data = "rotation " + std::to_string(i + 1);
        Check(BackUp(&name, data, titles[i]) == 0, what + " succeeds");
        Check(ReadText(backup / "data.bin") == data, what + " holds the save it was made from");
        Check(sceSaveDataCheckBackupData(&check) == 0 && std::strcmp(param.title, titles[i]) == 0, what + " replaces the last one's param");
        Check(!LeavesCopies("rotated"), what + " leaves no staged or old copy");
    }
    const auto previous = Snapshot(backup);
    const FailedStep failures[] = {{"backup.aside", 1}, {"backup.place", 1}};
    for (const FailedStep& failure : failures) {
        const std::string what = std::string("a backup whose ") + failure.step + " step fails";
        FailStep(failure.step, failure.call);
        const int error = BackUp(&name, "unsaved", "Unsaved");
        ClearFailingStep();
        Check(error == SaveDataErrorInternal, what + " gives the event error INTERNAL, got " + std::to_string(error));
        Check(Snapshot(backup) == previous, what + " keeps the previous backup byte for byte");
        param = {};
        Check(sceSaveDataCheckBackupData(&check) == 0 && std::strcmp(param.title, "Third") == 0, what + " leaves the previous backup usable");
        Check(!LeavesCopies("rotated"), what + " leaves no staged or old copy");
    }
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "the backup kept by the failed backups restores");
    Check(ReadText(std::filesystem::path("_sd") / "rotated" / "data.bin") == "rotation 3", "the restore puts back the third backup");
}

#ifdef _WIN32
bool Junction(const std::filesystem::path& link, const std::filesystem::path& target) {
    std::error_code error;
    if (!std::filesystem::create_directory(link, error)) return false;
    const auto printName = std::filesystem::absolute(target).make_preferred().wstring();
    const auto substituteName = L"\\??\\" + printName;
    struct MountPoint {
        ULONG tag;
        USHORT dataLength;
        USHORT reserved;
        USHORT substituteOffset;
        USHORT substituteLength;
        USHORT printOffset;
        USHORT printLength;
        wchar_t names[2048];
    } data{};
    if (substituteName.size() + printName.size() + 2 > std::size(data.names)) return false;
    data.tag = IO_REPARSE_TAG_MOUNT_POINT;
    data.substituteLength = static_cast<USHORT>(substituteName.size() * sizeof(wchar_t));
    data.printOffset = static_cast<USHORT>((substituteName.size() + 1) * sizeof(wchar_t));
    data.printLength = static_cast<USHORT>(printName.size() * sizeof(wchar_t));
    data.dataLength = static_cast<USHORT>(8 + data.printOffset + data.printLength + sizeof(wchar_t));
    std::memcpy(data.names, substituteName.c_str(), data.substituteLength + sizeof(wchar_t));
    std::memcpy(reinterpret_cast<char*>(data.names) + data.printOffset, printName.c_str(), data.printLength + sizeof(wchar_t));
    const HANDLE handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    bool set = false;
    if (handle != INVALID_HANDLE_VALUE) {
        DWORD returned = 0;
        set = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data, 8 + data.dataLength, nullptr, 0, &returned, nullptr) != 0;
        CloseHandle(handle);
    }
    if (!set) RemoveDirectoryW(link.c_str());
    return set;
}
#endif

bool LinkDirectory(const std::filesystem::path& link, const std::filesystem::path& target) {
#ifdef _WIN32
    return Junction(link, target);
#else
    std::error_code error;
    std::filesystem::create_directory_symlink(std::filesystem::absolute(target), link, error);
    return !error;
#endif
}

bool LinkFile(const std::filesystem::path& link, const std::filesystem::path& target) {
#ifdef _WIN32
    return CreateSymbolicLinkW(link.c_str(), std::filesystem::absolute(target).c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
#else
    std::error_code error;
    std::filesystem::create_symlink(std::filesystem::absolute(target), link, error);
    return !error;
#endif
}

void Unlink(const std::filesystem::path& link) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(link.c_str());
    const bool removed = attributes != INVALID_FILE_ATTRIBUTES && ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? RemoveDirectoryW(link.c_str()) != 0 : DeleteFileW(link.c_str()) != 0);
#else
    std::error_code error;
    const bool removed = std::filesystem::remove(link, error);
#endif
    Check(removed, "the link " + link.string() + " is removed");
}

void CheckLinkedPaths() {
    const auto outside = std::filesystem::absolute("outside");
    std::filesystem::create_directories(outside / "sentinel");
    WriteText(outside / "sentinel" / "keep.bin", "sentinel");
    std::filesystem::create_directories(outside / "old" / "escape");
    WriteText(outside / "old" / "escape" / "keep.bin", "sentinel");
    const auto sentinel = Snapshot(outside / "sentinel");
    const auto oldSentinel = Snapshot(outside / "old" / "escape");
    SceSaveDataDirName name{};
    std::memcpy(name.data, "escape", sizeof("escape"));
    Check(BackUp(&name, "inside", "Inside") == 0, "the escape save is backed up");
    const auto backup = std::filesystem::path("_sd_backup") / "escape" / "save";
    const auto kept = Snapshot(backup);
    const auto live = std::filesystem::path("_sd") / "escape";
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    const auto survives = [&](const std::string& what) {
        Check(Snapshot(outside / "sentinel") == sentinel && Snapshot(outside / "old" / "escape") == oldSentinel, what + ": the outside directory and its files survive");
        Check(Snapshot(backup) == kept, what + ": the backup is kept");
    };
    const auto restoreRefused = [&](const std::string& what) {
        Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorInternal, what + ": restoreBackupData is INTERNAL");
        survives(what);
    };
    const auto backupRefused = [&](const std::string& what) {
        Check(RemountWithBackup(&name) == SaveDataErrorInternal, what + ": the backup gives the event error INTERNAL");
        survives(what);
    };

    std::filesystem::remove_all(live);
    if (LinkDirectory(live, outside / "sentinel")) {
        restoreRefused("a save directory that links outside");
        backupRefused("a save directory that links outside");
        Unlink(live);
    } else {
        std::fprintf(stderr, "skipped the linked save directory: the link could not be created\n");
    }
    std::filesystem::create_directories(live);
    WriteText(live / "data.bin", "inside");

    if (LinkFile(live / "link.bin", outside / "sentinel" / "keep.bin")) {
        restoreRefused("a save with a file that links outside");
        backupRefused("a save with a file that links outside");
        Unlink(live / "link.bin");
    } else {
        std::fprintf(stderr, "skipped the linked file in a save: the link could not be created\n");
    }
    const auto inside = Snapshot(live);

    for (const char* root : {"_sd_backup_old", "_sd_transaction"}) {
        std::error_code error;
        std::filesystem::remove_all(root, error);
        const std::string what = std::string("a ") + root + " root that links outside";
        if (!LinkDirectory(root, outside / "old")) {
            std::fprintf(stderr, "skipped %s: the link could not be created\n", what.c_str());
            continue;
        }
        if (std::strcmp(root, "_sd_backup_old") == 0) {
            backupRefused(what);
        } else {
            restoreRefused(what);
        }
        Unlink(root);
    }

    Check(Snapshot(live) == inside, "the refused calls leave the save as it was");
    Check(sceSaveDataRestoreBackupData(&restore) == 0, "the save restores once its paths are plain again");
    Check(ReadText(live / "data.bin") == "inside", "the restore puts back the kept backup");
}

void CheckBackupGuestErrors() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "errors", sizeof("errors"));
    SaveDataParam param{};
    SaveDataCheckBackupData check{};
    check.dir_name = &name;
    check.param = &param;
    Check(BackUp(&name, "first", "First") == 0, "the first backup of a save succeeds");
    Check(BackUp(&name, "second", "Second") == 0, "a second sceSaveDataUmountWithBackup succeeds");
    Check(sceSaveDataCheckBackupData(&check) == 0 && std::strcmp(param.title, "Second") == 0, "the second backup replaces the first one's param");
    Check(ReadText(std::filesystem::path("_sd_backup") / "errors" / "save" / "data.bin") == "second", "the second backup replaces the first one's files");

    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountReadWrite, &mounted), "the save mounts for a backup whose copy fails");
    FailStep("backup.copy", 1);
    Check(sceSaveDataUmountWithBackup(&mounted.mount_point) == 0, "umountWithBackup returns 0 when the backup copy fails");
    ClearFailingStep();
    SaveDataEvent event{};
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.error_code == SaveDataErrorInternal, "a failed backup copy gives the event error INTERNAL, got " + std::to_string(event.error_code));
    SaveDataMountInfo info{};
    Check(sceSaveDataGetMountInfo(&mounted.mount_point, &info) == SaveDataErrorNotMounted, "a failed backup copy still unmounts the save");
    param = {};
    Check(sceSaveDataCheckBackupData(&check) == 0 && std::strcmp(param.title, "Second") == 0, "a failed backup copy keeps the previous backup");

    SceSaveDataTitleId other{};
    std::memcpy(other.data, "PPSA99999", sizeof("PPSA99999"));
    check.title_id = &other;
    Check(sceSaveDataCheckBackupData(&check) == SaveDataErrorNotFound, "checkBackupData with another title's id is NOT_FOUND");
    SaveDataRestoreBackupData restore{};
    restore.dir_name = &name;
    restore.title_id = &other;
    Check(sceSaveDataRestoreBackupData(&restore) == SaveDataErrorNotFound, "restoreBackupData with another title's id is NOT_FOUND");

    for (const char* invalid : {"..", "a/b"}) {
        const std::string label = std::string("\"") + invalid + "\"";
        SceSaveDataDirName bad{};
        std::memcpy(bad.data, invalid, std::strlen(invalid) + 1);
        SaveDataCheckBackupData badCheck{};
        badCheck.dir_name = &bad;
        Check(sceSaveDataCheckBackupData(&badCheck) == SaveDataErrorParameter, "checkBackupData of " + label + " is PARAMETER");
        SaveDataRestoreBackupData badRestore{};
        badRestore.dir_name = &bad;
        Check(sceSaveDataRestoreBackupData(&badRestore) == SaveDataErrorParameter, "restoreBackupData of " + label + " is PARAMETER");
        SaveDataMount3 mount{};
        mount.dir_name = &bad;
        mount.mount_mode = MountReadWrite | MountCreate2;
        SaveDataMountResult result{};
        Check(sceSaveDataMount3(&mount, &result) == SaveDataErrorParameter, "a save named " + label + " cannot be mounted to be backed up");
        SaveDataMountPoint point{};
        std::memcpy(point.data, invalid, std::strlen(invalid) + 1);
        Check(sceSaveDataUmountWithBackup(&point) == SaveDataErrorNotMounted, "umountWithBackup of the mount point " + label + " is NOT_MOUNTED");
    }
}

void CheckUmount2BackupModes() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "umount2_backup", sizeof("umount2_backup"));
    SaveDataMountPoint missing{};
    std::memcpy(missing.data, "/absent0", sizeof("/absent0"));
    for (const std::uint32_t mode : {0x10000u, 0x10001u}) {
        const std::string tag = "umount2(" + std::to_string(mode) + ")";
        Check(sceSaveDataUmount2(mode, nullptr) == SaveDataErrorParameter, tag + " null point is PARAMETER");
        Check(sceSaveDataUmount2(mode, reinterpret_cast<const SaveDataMountPoint*>(0x10)) == SaveDataErrorParameter, tag + " unmapped point is PARAMETER");
        Check(sceSaveDataUmount2(mode, &missing) == SaveDataErrorNotMounted, tag + " unmounted point is NOT_MOUNTED");

        SaveDataMountResult mounted{};
        Check(MountSave(&name, MountReadWrite | MountCreate2, &mounted), tag + " save mounts");
        const auto data = std::filesystem::path("_sd") / "umount2_backup" / "data.bin";
        const std::string body = "payload-" + std::to_string(mode);
        WriteText(data, body);
        const std::string title = "Title " + std::to_string(mode);
        Check(sceSaveDataSetParam(&mounted.mount_point, 1, title.c_str(), title.size() + 1) == 0, tag + " sets param");
        Check(sceSaveDataUmount2(mode, &mounted.mount_point) == 0, tag + " succeeds");
        SaveDataMountInfo info{};
        Check(sceSaveDataGetMountInfo(&mounted.mount_point, &info) == SaveDataErrorNotMounted, tag + " unmounts the save");

        SaveDataEvent event{};
        Check(sceSaveDataGetEventResult(nullptr, &event) == 0, tag + " posts an event");
        Check(event.type == 1, tag + " event type is UMOUNT_BACKUP");
        Check(event.error_code == 0, tag + " event error_code is 0");
        Check(event.user_id == 7, tag + " event user_id matches");
        Check(std::strncmp(event.title_id.data, "PPSA00000", sizeof(event.title_id.data)) == 0, tag + " event title_id matches");
        Check(std::strncmp(event.dir_name.data, "umount2_backup", sizeof(event.dir_name.data)) == 0, tag + " event dir_name matches");
        Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, tag + " leaves no duplicate events");

        SaveDataParam param{};
        SaveDataCheckBackupData check{};
        check.dir_name = &name;
        check.param = &param;
        Check(sceSaveDataCheckBackupData(&check) == 0, tag + " creates checkable backup");
        Check(std::strcmp(param.title, title.c_str()) == 0, tag + " backup stores title");
        Check(ReadText(std::filesystem::path("_sd_backup") / "umount2_backup" / "save" / "data.bin") == body, tag + " backup stores payload");
    }

    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountReadWrite, &mounted), "remount for mode 0 check");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "umount2(0) succeeds");
    SaveDataEvent empty{};
    Check(sceSaveDataGetEventResult(nullptr, &empty) == SaveDataErrorNotFound, "umount2(0) does not post a backup event");

    Check(MountSave(&name, MountReadWrite, &mounted), "remount for umount2 backup copy failure");
    FailStep("backup.copy", 1);
    Check(sceSaveDataUmount2(0x10000u, &mounted.mount_point) == 0, "umount2(0x10000) returns 0 when backup copy fails");
    ClearFailingStep();
    SaveDataEvent failedEvent{};
    Check(sceSaveDataGetEventResult(nullptr, &failedEvent) == 0 && failedEvent.type == 1 && failedEvent.error_code == SaveDataErrorInternal, "umount2(0x10000) reports INTERNAL when backup copy fails");
    SaveDataMountInfo info{};
    Check(sceSaveDataGetMountInfo(&mounted.mount_point, &info) == SaveDataErrorNotMounted, "umount2(0x10000) unmounts the save when backup copy fails");

    Check(sceSaveDataUmount2(2u, &missing) == SaveDataErrorNotMounted, "invalidate checks the mounted point");
    for (const std::uint32_t unknownMode : {4u, 0x20000u, 0x10002u}) {
        Check(Umount2Throws(unknownMode, &missing), "umount2 throws on unknown mode " + std::to_string(unknownMode));
    }

    SaveDataDelete del{};
    del.dir_name = &name;
    Check(sceSaveDataDelete(&del) == 0, "umount2 backup save deletes cleanly");

    SceSaveDataDirName forceName{};
    std::memcpy(forceName.data, "umount2_force", sizeof("umount2_force"));
    Check(sceSaveDataUmount2(1u, &missing) == SaveDataErrorNotMounted, "umount2(1) unmounted point is NOT_MOUNTED");
    SaveDataMountResult created{};
    Check(MountSave(&forceName, MountReadWrite | MountCreate2, &created), "umount2(1) save mounts with CREATE2");
    WriteText(std::filesystem::path("_sd") / "umount2_force" / "data.bin", "payload-force");
    Check(sceSaveDataUmount2(1u, &created.mount_point) == 0, "umount2(1) succeeds");
    Check(sceSaveDataGetMountInfo(&created.mount_point, &info) == SaveDataErrorNotMounted, "umount2(1) unmounts the save");
    SaveDataEvent forceEvent{};
    Check(sceSaveDataGetEventResult(nullptr, &forceEvent) == SaveDataErrorNotFound, "umount2(1) does not post a backup event");
    Check(!std::filesystem::exists(std::filesystem::path("_sd_backup") / "umount2_force"), "umount2(1) does not back up the save");
    Check(ReadText(std::filesystem::path("_sd") / "umount2_force" / "data.bin") == "payload-force", "umount2(1) keeps the written data");
    SaveDataDelete forceDel{};
    forceDel.dir_name = &forceName;
    Check(sceSaveDataDelete(&forceDel) == 0, "umount2(1) save deletes cleanly");
}

void SetDirectoryTime(const std::filesystem::path& path, std::int64_t seconds) {
#ifdef _WIN32
    const HANDLE handle = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        Check(false, "open the save directory to set its time");
        return;
    }
    const auto ticks = seconds * 10000000LL + 116444736000000000LL;
    const FILETIME time{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    Check(SetFileTime(handle, nullptr, nullptr, &time) != 0, "set the save directory time");
    CloseHandle(handle);
#else
    const std::chrono::sys_seconds time{std::chrono::seconds{seconds}};
    std::filesystem::last_write_time(path, std::chrono::file_clock::from_sys(time));
#endif
}

void CheckTransactionSaveTime() {
    SceSaveDataDirName name{"time-old"};
    const auto live = std::filesystem::path("_sd") / name.data;
    std::filesystem::create_directories(live);
    WriteText(live / "data", "original");
    std::filesystem::create_directories("_sd/time-new");
    constexpr std::int64_t original = 1700000000;
    SetDirectoryTime(live, original);
    SetDirectoryTime("_sd/time-new", original + 3600);
    const auto newestTime = [](const char* expected, const char* step) {
        SceSaveDataDirName pattern{"time-%"};
        SaveDataDirNameSearchCond cond{};
        cond.user_id = 7;
        cond.dir_name = &pattern;
        cond.key = 3;
        cond.order = 1;
        SceSaveDataDirName found{};
        SaveDataParam param{};
        SaveDataDirNameSearchResult result{};
        result.dir_names = &found;
        result.dir_names_num = 1;
        result.params = &param;
        Check(sceSaveDataDirNameSearch2(&cond, &result) == 0 && result.hit_num == 2 && result.set_num == 1 &&
              std::strcmp(found.data, expected) == 0, step);
        return param.mtime;
    };
    Check(newestTime("time-new", "find the newer save before prepare") == original + 3600, "initial time");
    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountReadWrite, &mounted), "mount the older save");
    SaveDataPrepareParam prepare{};
    prepare.resource = sceSaveDataCreateTransactionResource(0);
    Check(prepare.resource > 0 && sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "prepare the older save");
    std::int64_t prepared = 0;
    Check(sceSaveDataGetParam(&mounted.mount_point, 5, &prepared, sizeof(prepared), nullptr) == 0 &&
          prepared == original, "prepare must preserve the directory time of a save without parameters");
    SaveDataCommitParam commit{};
    commit.resource = prepare.resource;
    Check(sceSaveDataCommit(&commit) == 0, "commit without changing the save");
    Check(newestTime("time-new", "an unchanged commit must not move the older save to the front") == original + 3600,
          "keep the newer save time");
    const auto working = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    const auto checkFailedCommitTime = [&](const char* step, std::int64_t expected) {
        FailStep(step, 1);
        const int result = sceSaveDataCommit(&commit);
        ClearFailingStep();
        Check(result == SaveDataErrorInternal && stepCalls == 1, std::string("fail commit at ") + step);
        std::int64_t time = 0;
        Check(sceSaveDataGetParam(&mounted.mount_point, 5, &time, sizeof(time), nullptr) == 0 && time == expected,
              std::string("keep the mounted time after failure at ") + step);
    };
    WriteText(working / "data", "original");
    Check(sceSaveDataCommit(&commit) == 0, "commit identical bytes");
    Check(newestTime("time-new", "rewriting identical bytes must preserve save order") == original + 3600,
          "keep the newer save time after an identical write");
    WriteText(working / "data", "modified");
    checkFailedCommitTime("transaction.complete", original);
    Check(sceSaveDataCommit(&commit) == 0 && ReadText(live / "data") == "modified", "publish a same-size overwrite");
    const auto overwritten = newestTime("time-old", "overwriting a file must move the edited save to the front");
    Check(overwritten > original + 3600, "an overwrite must advance the fallback save time");
    Check(sceSaveDataGetParam(&mounted.mount_point, 5, &prepared, sizeof(prepared), nullptr) == 0 &&
          prepared == overwritten, "the mounted save and the published save must report the same time");
    Check(sceSaveDataCommit(&commit) == 0, "commit again without editing");
    Check(newestTime("time-old", "keep the overwritten save first") == overwritten, "keep the time of the overwrite");
    SetDirectoryTime(live, original + 5400);
    Check(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "prepare again after the published time changes");
    WriteText(working / "temp", "temporary");
    Check(std::filesystem::remove(working / "temp"), "remove the temporary file before commit");
    SetDirectoryTime(working, original + 6000);
    checkFailedCommitTime("transaction.begin", original + 6000);
    Check(sceSaveDataCommit(&commit) == 0, "commit after removing the temporary file");
    const auto retained = newestTime("time-old", "find the republished save");
    Check(retained == original + 5400, "an unchanged commit must keep the live time even when the working time differs");
    Check(sceSaveDataGetParam(&mounted.mount_point, 5, &prepared, sizeof(prepared), nullptr) == 0 &&
          prepared == retained, "the mounted save must report the retained live time");
    WriteText(working / "extra", "new data");
    SetDirectoryTime(working, original + 7200);
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "unmount the edited save");
    Check(newestTime("time-old", "find the edited save after unmount") == original + 7200,
          "unmount must publish the edited directory time");
    Check(MountSave(&name, MountReadWrite, &mounted) && sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0,
          "prepare the save again with a parameter file");
    const std::int64_t unset = 0;
    Check(sceSaveDataSetParam(&mounted.mount_point, 5, &unset, sizeof(unset)) == 0, "clear the stored time");
    const auto remounted = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    SetDirectoryTime(remounted, original);
    WriteText(remounted / "data", "restored");
    Check(sceSaveDataCommit(&commit) == 0, "commit the overwrite with a zero parameter time");
    Check(newestTime("time-old", "find the save with a zero parameter time") > original + 7200,
          "zero parameter time must also use the updated directory time");
    Check(sceSaveDataSetParam(&mounted.mount_point, 5, &original, sizeof(original)) == 0, "set an explicit save time");
    WriteText(remounted / "data", "explicit");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "publish the overwrite with an explicit time");
    Check(newestTime("time-new", "an explicit save time must take precedence") == original + 3600,
          "keep the other save first when the stored time is older");
    Check(sceSaveDataDeleteTransactionResource(prepare.resource) == 0, "release the save time transaction");
}

void CheckTransactionInvalidation() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "transaction", sizeof("transaction"));
    SaveDataPrepareParam prepare{};
    prepare.resource = sceSaveDataCreateTransactionResource(0);
    Check(prepare.resource > 0, "a transaction resource is created");
    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountCreate2, &mounted), "the new empty save mounts");
    const auto live = std::filesystem::path("_sd") / name.data;
    Check(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "prepare the new save");
    auto active = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    WriteText(active / "probe", "scratch");
    Check(sceSaveDataUmount2(2, &mounted.mount_point) == 0, "unmount invalidates the prepared write");
    Check(MountSave(&name, 1, &mounted), "the previously empty save can be reopened read-only");
    Check(!std::filesystem::exists(ResolveDiskPath_nid_no_patch(mounted.mount_point.data) / "probe"), "the uncommitted file is absent after remount");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the read-only save unmounts");

    Check(MountSave(&name, MountReadWrite, &mounted), "the same save can be prepared again");
    Check(sceSaveDataPrepare(&mounted.mount_point, &prepare) == 0, "prepare the existing save");
    active = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    WriteText(active / "keep", "committed");
    SaveDataParam metadata{};
    std::memcpy(metadata.title, "saved", sizeof("saved"));
    Check(sceSaveDataSetParam(&mounted.mount_point, 0, &metadata, sizeof(metadata)) == 0, "metadata can be prepared");
    SaveDataCommitParam commit{};
    commit.resource = prepare.resource;
    FailStep("transaction.place", 2);
    Check(sceSaveDataCommit(&commit) == SaveDataErrorInternal, "failure while publishing metadata is reported");
    ClearFailingStep();
    Check(!std::filesystem::exists(live / "keep") && !std::filesystem::exists(live.string() + ".param"), "a failed commit retains the previous file and metadata state");
    FailStep("transaction.complete", 1);
    Check(sceSaveDataCommit(&commit) == SaveDataErrorInternal && stepCalls == 1, "failed record retirement reports a failed commit");
    ClearFailingStep();
    Check(!std::filesystem::exists(live / "keep") && !std::filesystem::exists(live.string() + ".param"), "failed retirement rolls back both replacements");
    FailStep("transaction.retire.flush", 1);
    Check(sceSaveDataCommit(&commit) == 0 && stepCalls == 1, "a flush failure after record retirement preserves the successful commit result");
    ClearFailingStep();
    Check(ReadText(live / "keep") == "committed", "the committed contents reach the save");
    std::filesystem::remove(active / "keep");
    WriteText(active / "probe", "another change");
    std::memcpy(metadata.title, "dirty", sizeof("dirty"));
    Check(sceSaveDataSetParam(&mounted.mount_point, 0, &metadata, sizeof(metadata)) == 0, "metadata can change after commit");
    Check(sceSaveDataUmount2(2, &mounted.mount_point) == 0, "invalidate the changes made after commit");
    Check(MountSave(&name, 1, &mounted), "reopen the last committed version");
    active = ResolveDiskPath_nid_no_patch(mounted.mount_point.data);
    Check(ReadText(active / "keep") == "committed" && !std::filesystem::exists(active / "probe"), "commit survives invalidate and the later changes disappear");
    SaveDataParam reopened{};
    Check(sceSaveDataGetParam(&mounted.mount_point, 0, &reopened, sizeof(reopened), nullptr) == 0 && std::strcmp(reopened.title, "saved") == 0, "committed metadata also survives invalidation");
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "the final read-only mount releases normally");
    SaveDataEvent event{};
    Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, "invalidation produces no backup event");
    Check(sceSaveDataDeleteTransactionResource(prepare.resource) == 0, "the transaction resource releases");
}

void CheckTransactionPerFile() {
    SceSaveDataDirName name{};
    std::memcpy(name.data, "per_file", sizeof("per_file"));
    SaveDataMountResult mounted{};
    Check(MountSave(&name, MountCreate2, &mounted), "the save with one transaction per file mounts");
    const auto live = std::filesystem::path("_sd") / name.data;
    const std::array<std::uint32_t, 5> modes{0, 0, 1, 2, 3};
    int result = 0;
    for (std::size_t index = 0; index < modes.size(); ++index) {
        const std::string file = "file" + std::to_string(index);
        SaveDataPrepareParam prepare{};
        prepare.resource = sceSaveDataCreateTransactionResource(0);
        prepare.prepare_mode = modes[index];
        SaveDataPrepareParam next{};
        next.resource = sceSaveDataCreateTransactionResource(0);
        const std::string what = " for " + file + " with prepare mode " + std::to_string(modes[index]);
        const auto commits = [&](std::int32_t resource) {
            SaveDataCommitParam commit{};
            commit.resource = resource;
            return sceSaveDataCommit(&commit);
        };
        const auto keepsMount = [&](const std::string& state) {
            Check(sceSaveDataPrepare(&mounted.mount_point, &next) == SaveDataErrorBusy, state + " keeps its mount" + what);
        };
        const auto failsToCommit = [&] {
            FailStep("transaction.place", 1);
            Check(commits(prepare.resource) == SaveDataErrorInternal, "a failed commit is reported" + what);
            ClearFailingStep();
        };
        Check(!PrepareThrows(&mounted.mount_point, prepare, &result) && result == 0, "the mount is prepared with a new resource" + what);
        WriteText(ResolveDiskPath_nid_no_patch(mounted.mount_point.data) / file, file);
        Check(!std::filesystem::exists(live / file), "the write waits for its commit" + what);
        static_cast<void>(commits(next.resource));
        keepsMount("a transaction after another resource's commit");
        failsToCommit();
        keepsMount("a transaction after a failed commit");
        Check(commits(prepare.resource) == 0 && ReadText(live / file) == file, "the commit publishes the file" + what);
        Check(!PrepareThrows(&mounted.mount_point, prepare, &result) && result == 0, "the same resource prepares again" + what);
        keepsMount("a transaction prepared again");
        Check(commits(prepare.resource) == 0, "the transaction prepared again commits" + what);
        failsToCommit();
        keepsMount("a transaction whose last commit failed");
        Check(commits(prepare.resource) == 0, "the last commit succeeds" + what);
        Check(sceSaveDataDeleteTransactionResource(prepare.resource) == 0, "the resource releases" + what);
    }
    for (const std::uint32_t mode : {4u, 5u, 0x80000000u}) {
        SaveDataPrepareParam unknown{};
        unknown.resource = sceSaveDataCreateTransactionResource(0);
        unknown.prepare_mode = mode;
        Check(PrepareThrows(&mounted.mount_point, unknown, &result), "prepare throws on unknown mode " + std::to_string(mode));
    }
    Check(sceSaveDataUmount2(1, &mounted.mount_point) == 0, "the save with one transaction per file unmounts");
    for (std::size_t index = 0; index < modes.size(); ++index) {
        const std::string file = "file" + std::to_string(index);
        Check(ReadText(live / file) == file, "the unmounted save keeps " + file);
    }
}

void CheckCommitBackup() {
    const std::array<std::string, 2> saves{"commit_backup_a", "commit_backup_b"};
    std::array<SaveDataMountResult, 2> mounted{};
    SaveDataPrepareParam prepare{};
    prepare.resource = sceSaveDataCreateTransactionResource(0);
    for (std::size_t i = 0; i < saves.size(); ++i) {
        SceSaveDataDirName name{};
        std::memcpy(name.data, saves[i].c_str(), saves[i].size() + 1);
        Check(MountSave(&name, MountReadWrite | MountCreate2, &mounted[i]), saves[i] + " mounts");
        SaveDataParam metadata{};
        std::memcpy(metadata.title, saves[i].c_str(), saves[i].size() + 1);
        Check(sceSaveDataSetParam(&mounted[i].mount_point, 0, &metadata, sizeof(metadata)) == 0, saves[i] + " stores its metadata");
        Check(sceSaveDataPrepare(&mounted[i].mount_point, &prepare) == 0, saves[i] + " is prepared");
    }
    const auto write = [&](const std::string& body) {
        for (const auto& mount : mounted) WriteText(ResolveDiskPath_nid_no_patch(mount.mount_point.data) / "data.bin", body);
    };
    const auto live = [&](std::size_t i) { return ReadText(std::filesystem::path("_sd") / saves[i] / "data.bin"); };
    const auto backup = [&](std::size_t i) { return ReadText(std::filesystem::path("_sd_backup") / saves[i] / "save" / "data.bin"); };
    const auto noEvent = [&](const std::string& what) {
        SaveDataEvent event{};
        Check(sceSaveDataGetEventResult(nullptr, &event) == SaveDataErrorNotFound, what + " posts no further event");
    };
    const auto events = [&](int error, const std::string& what) {
        for (const auto& save : saves) {
            SaveDataEvent event{};
            Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.type == 4, what + " posts a commit backup event for " + save);
            Check(event.error_code == error && event.user_id == 7, what + " reports the result and the user of " + save);
            Check(std::strncmp(event.title_id.data, "PPSA00000", sizeof(event.title_id.data)) == 0 && event.dir_name.data == save, what + " names " + save);
        }
        noEvent(what);
    };
    int result = -1;

    write("first");
    Check(!CommitThrows(prepare.resource, 0, &result) && result == 0, "commit mode 0 succeeds");
    Check(live(0) == "first" && live(1) == "first", "commit mode 0 publishes both saves");
    Check(!std::filesystem::exists(std::filesystem::path("_sd_backup") / saves[0]), "commit mode 0 makes no backup");
    noEvent("commit mode 0");

    write("second");
    Check(sceSaveDataCommit(reinterpret_cast<const SaveDataCommitParam*>(0x10)) == SaveDataErrorParameter, "commit with an unreadable parameter is PARAMETER");
    Check(live(0) == "first" && live(1) == "first" && !std::filesystem::exists(std::filesystem::path("_sd_backup") / saves[0]), "an unreadable parameter publishes nothing");
    noEvent("an unreadable parameter");
    for (const std::uint32_t mode : {2u, 3u, 4u, 0x10000u, 0x80000000u, 0x80000001u}) {
        write("refused " + std::to_string(mode));
        Check(CommitThrows(prepare.resource, mode, &result), "commit throws on unknown mode " + std::to_string(mode));
        Check(live(0) == "first" && live(1) == "first", "commit mode " + std::to_string(mode) + " publishes nothing");
        Check(!std::filesystem::exists(std::filesystem::path("_sd_backup") / saves[0]), "commit mode " + std::to_string(mode) + " makes no backup");
        noEvent("commit mode " + std::to_string(mode));
    }
    write("second");
    FailStep("transaction.place", 1);
    Check(!CommitThrows(prepare.resource, 1, &result) && result == SaveDataErrorInternal, "commit mode 1 reports a failed publication");
    ClearFailingStep();
    Check(live(0) == "first" && !std::filesystem::exists(std::filesystem::path("_sd_backup") / saves[0]), "a failed publication makes no backup");
    noEvent("a failed publication");

    Check(!CommitThrows(prepare.resource, 1, &result) && result == 0, "commit mode 1 succeeds");
    for (std::size_t i = 0; i < saves.size(); ++i) {
        Check(live(i) == "second", "commit mode 1 publishes " + saves[i]);
        Check(backup(i) == "second", "commit mode 1 backs up " + saves[i]);
        SaveDataMountInfo info{};
        Check(sceSaveDataGetMountInfo(&mounted[i].mount_point, &info) == 0, "commit mode 1 keeps the mount of " + saves[i]);
    }
    events(0, "commit mode 1");

    write("third");
    FailStep("backup.copy", 1);
    Check(!CommitThrows(prepare.resource, 1, &result) && result == 0, "a failed backup does not fail the commit");
    ClearFailingStep();
    Check(live(0) == "third" && live(1) == "third", "the commit with a failed backup publishes both saves");
    Check(backup(0) == "second" && backup(1) == "third", "a failed backup keeps the previous copy and the other save is backed up");
    SaveDataEvent event{};
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.type == 4 && event.error_code == SaveDataErrorInternal, "a failed backup is reported in its event");
    Check(sceSaveDataGetEventResult(nullptr, &event) == 0 && event.type == 4 && event.error_code == 0, "the other backup reports success");
    noEvent("a commit with a failed backup");

    const std::int32_t unused = sceSaveDataCreateTransactionResource(0);
    Check(!CommitThrows(unused, 1, &result) && result == 0, "commit mode 1 without a prepared save succeeds");
    Check(CommitThrows(unused, 2, &result), "commit mode 2 without a prepared save throws");
    noEvent("commit mode 1 without a prepared save");
    for (const auto& mount : mounted) Check(sceSaveDataUmount2(0, &mount.mount_point) == 0, "the backed up save unmounts");
    Check(sceSaveDataDeleteTransactionResource(prepare.resource) == 0 && sceSaveDataDeleteTransactionResource(unused) == 0, "the commit backup resources release");
}

bool BlockPublicationAndRollback(const char* step, const char* path) {
    if (std::strcmp(step, "transaction.rollback") == 0) return false;
    return std::strcmp(step, "transaction.place") != 0 || !std::string_view(path).ends_with("/recovery-b.param");
}

void CheckFailedPublicationRecovery() {
    SceSaveDataDirName names[2]{};
    std::strcpy(names[0].data, "recovery-a");
    std::strcpy(names[1].data, "recovery-b");
    SaveDataPrepareParam prepare{};
    prepare.resource = sceSaveDataCreateTransactionResource(0);
    SaveDataMountResult mounted[2]{};
    std::filesystem::path staged[2];
    std::filesystem::path live[2];
    for (std::size_t i = 0; i < 2; ++i) {
        Check(MountSave(&names[i], MountCreate2, &mounted[i]), "the recovery fixture mounts");
        live[i] = std::filesystem::path("_sd") / names[i].data;
        WriteText(live[i] / "payload", "committed");
        SaveDataParam metadata{};
        std::strcpy(metadata.title, "previous");
        Check(sceSaveDataSetParam(&mounted[i].mount_point, 0, &metadata, sizeof(metadata)) == 0, "save the original metadata");
        Check(sceSaveDataPrepare(&mounted[i].mount_point, &prepare) == 0, "prepare both recovery fixture saves");
        staged[i] = ResolveDiskPath_nid_no_patch(mounted[i].mount_point.data);
        WriteText(staged[i] / "payload", "pending");
        std::strcpy(metadata.title, "candidate");
        Check(sceSaveDataSetParam(&mounted[i].mount_point, 0, &metadata, sizeof(metadata)) == 0, "change the prepared metadata");
    }
    SaveDataCommitParam commit{};
    commit.resource = prepare.resource;
    SaveDataSetFileStepHook_nid_no_patch(BlockPublicationAndRollback);
    Check(sceSaveDataCommit(&commit) == SaveDataErrorInternal, "the failed publication and its failed rollback are reported");
    Check(ReadText(live[0] / "payload") == "pending" && !std::filesystem::exists(live[1].string() + ".param"),
          "the interrupted publication left both saves in need of recovery");
    Check(sceSaveDataUmount2(2, &mounted[0].mount_point) == SaveDataErrorInternal, "invalidate refuses to drop the mount before recovery succeeds");
    Check(ReadText(staged[0] / "payload") == "pending" && ReadText(staged[1] / "payload") == "pending", "failed recovery keeps both prepared copies");
    ClearFailingStep();
    for (std::size_t i = 0; i < 2; ++i) {
        Check(sceSaveDataUmount2(2, &mounted[i].mount_point) == 0, "invalidate succeeds after recovery");
        Check(MountSave(&names[i], 1, &mounted[i]), "the recovered save remounts");
        SaveDataParam metadata{};
        Check(sceSaveDataGetParam(&mounted[i].mount_point, 0, &metadata, sizeof(metadata), nullptr) == 0 && std::strcmp(metadata.title, "previous") == 0,
              "recovery restores the original metadata");
        Check(ReadText(live[i] / "payload") == "committed", "recovery restores the original payload");
        Check(sceSaveDataUmount2(0, &mounted[i].mount_point) == 0, "the recovered mount releases");
    }
    Check(!std::filesystem::exists("_sd_transaction/publication"), "successful recovery retires the publication record");
    Check(sceSaveDataDeleteTransactionResource(prepare.resource) == 0, "the recovery fixture resource releases");
}

void CheckStartupPublicationRecovery() {
    const auto pending = std::filesystem::path("_sd_transaction/publication");
    const auto first = pending / "startup-a";
    const auto second = pending / "startup-b";
    std::filesystem::create_directories(first / "previous");
    std::filesystem::create_directories(second / "previous");
    std::filesystem::create_directories(second / "next");
    std::filesystem::create_directories("_sd/startup-a");
    WriteText(first / "previous/payload", "previous A");
    WriteText(first / "previous.param", "previous metadata");
    WriteText(first / "state", std::string(1, char{0x3b}));
    WriteText("_sd/startup-a/payload", "published A");
    WriteText("_sd/startup-a.param", "published metadata");
    WriteText("_sd/startup-a.blocks", "new sidecar");
    WriteText(second / "previous/payload", "previous B");
    WriteText(second / "next/payload", "prepared B");
    WriteText(second / "state", std::string(1, char{0x09}));
    FailStep("transaction.rollback", 1);
    Check(sceSaveDataInitialize3(nullptr) == SaveDataErrorInternal, "startup reports an interrupted recovery that cannot finish");
    Check(std::filesystem::exists(pending), "startup preserves the incomplete publication after a failed recovery");
    ClearFailingStep();
    FailStep("transaction.recovery.flush", 1);
    Check(sceSaveDataInitialize3(nullptr) == SaveDataErrorInternal && stepCalls == 1, "a save-root flush failure leaves recovery incomplete");
    ClearFailingStep();
    Check(ReadText("_sd/startup-a/payload") == "previous A" && ReadText("_sd/startup-b/payload") == "previous B" &&
          std::filesystem::exists(pending), "recovery keeps the record after the old files are visible");
    FailStep("transaction.recovery.flush", 2);
    Check(sceSaveDataInitialize3(nullptr) == 0 && stepCalls == 1, "startup retries the save-root flush after the files have been restored");
    ClearFailingStep();
    Check(ReadText("_sd/startup-a/payload") == "previous A" && ReadText("_sd/startup-b/payload") == "previous B", "startup restores both original saves");
    Check(ReadText("_sd/startup-a.param") == "previous metadata", "startup restores original metadata");
    Check(!std::filesystem::exists("_sd/startup-a.blocks"), "startup discards a sidecar that did not previously exist");
    Check(!std::filesystem::exists(pending), "startup retires the resolved publication");
    Check(sceSaveDataTerminate() == 0, "the recovered SaveData context terminates");
}

void CheckMountCapacityAndLifecycle() {
    Check(sceSaveDataAbort() == 0, "abort after init succeeds");
    Check(sceSaveDataClearProgress() == 0, "clearProgress after init succeeds");

    SceSaveDataDirName dirA{};
    std::memcpy(dirA.data, "count-a", sizeof("count-a"));
    SaveDataMount3 mountA{};
    mountA.dir_name = &dirA;
    mountA.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult resultA{};
    Check(sceSaveDataMount3(&mountA, &resultA) == 0, "mountA succeeds");
    SaveDataMountResult duplicate{};
    Check(sceSaveDataMount3(&mountA, &duplicate) == SaveDataErrorBusy, "duplicate mount is busy");

    SceSaveDataDirName dirB{};
    std::memcpy(dirB.data, "count-b", sizeof("count-b"));
    SaveDataMount3 mountB{};
    mountB.dir_name = &dirB;
    mountB.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult resultB{};
    Check(sceSaveDataMount3(&mountB, &resultB) == 0, "mountB succeeds");

    SceSaveDataDirName dirC{};
    std::memcpy(dirC.data, "count-c", sizeof("count-c"));
    SaveDataMount3 mountC{};
    mountC.dir_name = &dirC;
    mountC.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult resultC{};
    Check(sceSaveDataMount3(&mountC, &resultC) == 0, "mountC succeeds");

    Check(sceSaveDataUmount2(0, &resultB.mount_point) == 0, "unmountB succeeds");

    Check(sceSaveDataUmount2(0, &resultA.mount_point) == 0, "unmountA succeeds");

    Check(sceSaveDataUmount2(0, &resultC.mount_point) == 0, "unmountC succeeds");

    std::array<SceSaveDataDirName, 17> names{};
    std::array<SaveDataMountResult, 16> mounted{};
    for (std::size_t index = 0; index < mounted.size(); ++index) {
        std::snprintf(names[index].data, sizeof(names[index].data), "capacity-%zu", index);
        SaveDataMount3 request{};
        request.dir_name = &names[index];
        request.mount_mode = MountReadWrite | MountCreate2;
        Check(sceSaveDataMount3(&request, &mounted[index]) == 0, "mount at capacity index " + std::to_string(index));
    }
    std::memcpy(names.back().data, "capacity-overflow", sizeof("capacity-overflow"));
    SaveDataMount3 overflow{};
    overflow.dir_name = &names.back();
    for (const auto mode : {MountReadWrite | MountCreate2, MountReadWrite | MountCreate}) {
        overflow.mount_mode = mode;
        SaveDataMountResult rejected;
        std::memset(&rejected, 0xCE, sizeof(rejected));
        const auto rejectedBefore = rejected;
        Check(sceSaveDataMount3(&overflow, &rejected) == SaveDataErrorMountFull, "mount beyond capacity is rejected with mode " + std::to_string(mode));
        Check(std::memcmp(&rejected, &rejectedBefore, sizeof(rejected)) == 0, "mount beyond capacity preserves result with mode " + std::to_string(mode));
    }
    Check(sceSaveDataUmount2(0, &mounted[8].mount_point) == 0, "unmount single capacity slot succeeds");
    SceSaveDataDirName reclaimedName{};
    std::memcpy(reclaimedName.data, "capacity-reclaimed", sizeof("capacity-reclaimed"));
    SaveDataMount3 reclaimedMount{};
    reclaimedMount.dir_name = &reclaimedName;
    reclaimedMount.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult reclaimedResult{};
    Check(sceSaveDataMount3(&reclaimedMount, &reclaimedResult) == 0, "mount after freeing capacity slot succeeds");
    overflow.mount_mode = MountReadWrite | MountCreate2;
    Check(sceSaveDataMount3(&overflow, nullptr) == SaveDataErrorParameter, "mount beyond capacity with null result is parameter error");
    SaveDataMountResult secondRejected{};
    Check(sceSaveDataMount3(&overflow, &secondRejected) == SaveDataErrorMountFull, "mount beyond capacity after re-fill is rejected");
    Check(sceSaveDataUmount2(0, &reclaimedResult.mount_point) == 0, "reclaimed unmount succeeds");
    for (std::size_t index = 0; index < mounted.size(); ++index) {
        if (index == 8) continue;
        Check(sceSaveDataUmount2(0, &mounted[index].mount_point) == 0, "capacity unmount succeeds");
    }
}


void CheckNewSaveDoesNotInheritOrphanedBlocks() {
    std::filesystem::create_directories("_sd");
    WriteText(std::filesystem::path("_sd") / "fresh-quota.blocks", "96\n");
    SceSaveDataDirName directory{};
    std::memcpy(directory.data, "fresh-quota", sizeof("fresh-quota"));
    SaveDataMount3 request{};
    request.dir_name = &directory;
    request.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult result{};
    if (sceSaveDataMount3(&request, &result) != 0) {
        Check(false, "CREATE2 with an orphaned block count succeeds");
        return;
    }
    SaveDataMountInfo info{};
    Check(sceSaveDataGetMountInfo(&result.mount_point, &info) == 0 && info.blocks == 16384,
          "a new save created with zero blocks gets the default quota despite orphaned size metadata");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "unmount the new save");
    request.mount_mode = MountReadWrite;
    if (sceSaveDataMount3(&request, &result) != 0) {
        Check(false, "reopen the new save");
        return;
    }
    Check(sceSaveDataGetMountInfo(&result.mount_point, &info) == 0 && info.blocks == 16384,
          "reopening the new save retains its default quota");
    Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "unmount the reopened save");
}

void CheckRecreatedSaveParams() {
    SceSaveDataDirName name{"reused"};
    SaveDataMount3 request{};
    request.dir_name = &name;
    request.mount_mode = MountReadWrite | MountCreate2;
    SaveDataMountResult mounted{};
    Check(sceSaveDataMount3(&request, &mounted) == 0, "create the original save");
    for (const auto mode : {MountCreate, MountCreate2}) {
        const std::int64_t oldTime = 12345;
        Check(sceSaveDataSetParam(&mounted.mount_point, 1, "old", 4) == 0, "set the old save title");
        Check(sceSaveDataSetParam(&mounted.mount_point, 5, &oldTime, sizeof(oldTime)) == 0, "set the old save time");
        Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "close the old save");
        request.mount_mode = MountReadWrite | MountCreate2;
        Check(sceSaveDataMount3(&request, &mounted) == 0 && mounted.mount_status == 0, "reopen the existing save");
        SaveDataParam param{};
        Check(sceSaveDataGetParam(&mounted.mount_point, 0, &param, sizeof(param), nullptr) == 0 &&
              std::strcmp(param.title, "old") == 0 && param.mtime == oldTime, "CREATE2 preserves existing save parameters");
        Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "close the reopened save");
        Check(std::filesystem::remove("_sd/reused"), "leave only the old parameter file");
        request.mount_mode = MountReadWrite | mode;
        Check(sceSaveDataMount3(&request, &mounted) == 0 && mounted.mount_status == 1, "reuse the save name");
        Check(sceSaveDataGetParam(&mounted.mount_point, 0, &param, sizeof(param), nullptr) == 0 &&
              param.title[0] == '\0' && param.mtime > oldTime, "a new save inherited the old title or time with mode " + std::to_string(mode));
    }
    Check(sceSaveDataUmount2(0, &mounted.mount_point) == 0, "close the replacement save");
}

void CheckHostMountFailures() {
    const auto previous = std::filesystem::current_path();
    const auto root = previous / "mount-host-failures";
    std::filesystem::create_directories(root / "previous-alias");
    std::filesystem::current_path(root);
    const auto writeFixture = [](const char* path, const char* text) {
        auto* file = std::fopen(path, "wb");
        Check(file != nullptr, std::string("open fixture ") + path);
        if (file == nullptr) return;
        const bool written = std::fputs(text, file) >= 0;
        const bool closed = std::fclose(file) == 0;
        Check(written && closed, std::string("write fixture ") + path);
    };
    const auto checkFailure = [&](const char* name, std::uint32_t mode, std::uint64_t blocks, const std::string& label) {
        SceSaveDataDirName directory{};
        std::snprintf(directory.data, sizeof(directory.data), "%s", name);
        SaveDataMount3 request{};
        request.dir_name = &directory;
        request.mount_mode = mode;
        request.blocks = blocks;
        SaveDataMountResult result;
        std::memset(&result, 0xCD, sizeof(result));
        const auto before = result;
        const auto alias = std::filesystem::absolute("previous-alias").string();
        AddPathAlias_nid_no_patch("/savedata0", alias.c_str());
        const auto resolvedBefore = ResolvePath_nid_no_patch("/savedata0/probe");
        try {
            Check(sceSaveDataMount3(&request, &result) == static_cast<int>(0x809F000B), label + " returns INTERNAL");
        } catch (const std::exception& error) {
            Check(false, label + " throws: " + error.what());
        }
        Check(std::memcmp(&result, &before, sizeof(result)) == 0, label + " preserves the mount result");
        Check(ResolvePath_nid_no_patch("/savedata0/probe") == resolvedBefore, label + " preserves the path alias");
        SaveDataMountPoint point{};
        std::memcpy(point.data, "/savedata0", sizeof("/savedata0"));
        SaveDataMountInfo info{};
        const auto mounted = sceSaveDataGetMountInfo(&point, &info);
        Check(mounted == SaveDataErrorNotMounted, label + " consumes no mount slot");
        if (mounted == 0) sceSaveDataUmount2(0, &point);
        RemovePathAlias_nid_no_patch("/savedata0");
    };
    writeFixture("_sd", "not a directory");
    for (const auto mode : {MountReadWrite | MountCreate, MountReadWrite | MountCreate2}) {
        checkFailure("blocked", mode, 96, "save-root file with mode " + std::to_string(mode));
        Check(std::filesystem::is_regular_file("_sd"), "a failed mount preserves the blocking file");
    }
    Check(std::filesystem::remove("_sd"), "remove the blocked save-root fixture");
    std::filesystem::create_directories("_sd/metadata.blocks");
    writeFixture("_sd/metadata.blocks/keep", "preserve this directory");
    checkFailure("metadata", MountReadWrite | MountCreate2, 96, "size metadata path is a directory");
    Check(!std::filesystem::exists("_sd/metadata"), "failed size persistence removes the newly created empty save");
    Check(std::filesystem::is_regular_file("_sd/metadata.blocks/keep"), "failed size persistence preserves the blocking directory");
    std::filesystem::remove_all("_sd/metadata.blocks");
    std::filesystem::create_directory("_sd/metadata.param");
    checkFailure("metadata", MountReadWrite | MountCreate2, 96, "parameter path is a directory");
    Check(std::filesystem::is_directory("_sd/metadata.param") && !std::filesystem::exists("_sd/metadata") &&
          !std::filesystem::exists("_sd/metadata.blocks"), "a parameter conflict must leave the other directory intact and create no save");
    std::filesystem::remove("_sd/metadata.param");
    MountAndCheck("metadata", MountReadWrite | MountCreate2, 1u, "mount after repairing host storage");

    const auto refuseResult = [&](const char* name, std::uint32_t mode) {
        SceSaveDataDirName directory{};
        std::snprintf(directory.data, sizeof(directory.data), "%s", name);
        SaveDataMount3 request{};
        request.dir_name = &directory;
        request.mount_mode = mode;
        request.blocks = 128;
        Check(sceSaveDataMount3(&request, reinterpret_cast<SaveDataMountResult*>(0x10)) == SaveDataErrorParameter,
              "mount with an unwritable result returns PARAMETER");
    };
    refuseResult("fresh-refused", MountReadWrite | MountCreate2);
    Check(!std::filesystem::exists("_sd/fresh-refused") && !std::filesystem::exists("_sd/fresh-refused.blocks"),
          "refused CREATE2 does not create a save or its size metadata");
    std::filesystem::create_directory("_sd/existing-refused");
    refuseResult("existing-refused", MountReadWrite);
    Check(std::filesystem::is_directory("_sd/existing-refused") && !std::filesystem::exists("_sd/existing-refused.blocks"),
          "refused mount does not add size metadata to an existing save");
    writeFixture("_sd/old-size.blocks", "96\n");
    refuseResult("old-size", MountReadWrite | MountCreate2);
    std::ifstream oldSize("_sd/old-size.blocks");
    unsigned blocks = 0;
    Check((oldSize >> blocks) && blocks == 96 && !std::filesystem::exists("_sd/old-size"),
          "refused CREATE2 preserves pre-existing size metadata");
    oldSize.close();
    std::filesystem::current_path(previous);
    std::filesystem::remove_all(root);
}

}

int main() {
    const auto root = std::filesystem::temp_directory_path() / ("anyps5-savedata-mount-status-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root);
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    Check(sceSaveDataAbort() == SaveDataErrorNotInitialized, "abort pre-init is NOT_INITIALIZED");
    Check(sceSaveDataClearProgress() == SaveDataErrorNotInitialized, "clearProgress pre-init is NOT_INITIALIZED");
    Check(sceSaveDataTerminate() == SaveDataErrorNotInitialized, "terminate pre-init is NOT_INITIALIZED");
    {
        std::uint32_t preInitVal = 0xdead;
        Check(sceSaveDataIsMounted(0, &preInitVal) == SaveDataErrorNotInitialized, "isMounted pre-init is NOT_INITIALIZED");
    }
    Check(sceSaveDataGetMountedSaveDataCount(0, nullptr) == SaveDataErrorNotInitialized, "mounted count pre-init is NOT_INITIALIZED");
    CheckUnmountedCalls();
    Check(sceSaveDataSyncSaveDataMemory(nullptr) == static_cast<int>(0x809F0000), "null param rejected in memory sync");
    Check(sceSaveDataInitialize3(nullptr) == 0, "SaveData initializes");
    std::uint32_t mounted = 0;
    Check(sceSaveDataIsMounted(0, &mounted) == 0 && mounted == 0, "isMounted is 0 before any mount");
    Check(sceSaveDataGetMountedSaveDataCount(0, nullptr) == SaveDataErrorParameter, "mounted count null count is PARAMETER");
    Check(sceSaveDataGetMountedSaveDataCount(0, &mounted) == 0 && mounted == 0, "mounted count is zero before a mount");
    mounted = 0x5a5a5a5a;
    Check(MountedCountThrows(0x7fffffff, &mounted), "mounted count throws for a nonzero first argument");
    Check(mounted == 0x5a5a5a5a, "mounted count writes nothing before throwing");
    CheckHostMountFailures();
    CheckNewSaveDoesNotInheritOrphanedBlocks();
    CheckRecreatedSaveParams();
    CheckMountCapacityAndLifecycle();
    {
        SceSaveDataDirName dirName{};
        std::memcpy(dirName.data, "ismounted", sizeof("ismounted"));
        SaveDataMount3 mount{};
        mount.dir_name = &dirName;
        mount.mount_mode = MountReadWrite | MountCreate2;
        SaveDataMountResult result{};
        Check(sceSaveDataMount3(&mount, &result) == 0, "isMounted: mounts");
        std::uint32_t isMountedVal = 0;
        Check(sceSaveDataIsMounted(0, &isMountedVal) == 0 && isMountedVal == 1, "isMounted writes 1 while a save is mounted");
        Check(sceSaveDataUmount2(0, &result.mount_point) == 0, "isMounted: unmounts");
        isMountedVal = 0xdead;
        Check(sceSaveDataIsMounted(0, &isMountedVal) == 0 && isMountedVal == 0, "isMounted writes 0 after unmount");
    }
    MountAndCheck("fresh", MountReadWrite | MountCreate2, 1u, "CREATE2 of a missing save");
    MountAndCheck("fresh", MountReadWrite | MountCreate2, 0u, "CREATE2 of an existing save");
    MountAndCheck("made", MountReadWrite | MountCreate, 1u, "CREATE of a missing save");
    MountAndCheck("made", MountReadWrite, 0u, "open of an existing save");
    CheckFailedMountKeepsResult();
    CheckEquivalentMounts();
    CheckInvalidNamesAreRejected();
    CheckBackups();
    CheckReadOnlyFiles();
    CheckPlayerSlots();
    CheckExplicitBackup();
    CheckCorruptBackups();
    CheckStagedRestore();
    CheckBackupSwap();
    CheckLinkedPaths();
    CheckBackupGuestErrors();
    CheckUmount2BackupModes();
    CheckTransactionSaveTime();
    CheckTransactionInvalidation();
    CheckTransactionPerFile();
    CheckCommitBackup();
    CheckFailedPublicationRecovery();
    Check(sceSaveDataTerminate() == 0, "SaveData terminates");
    CheckStartupPublicationRecovery();
    Check(sceSaveDataAbort() == SaveDataErrorNotInitialized, "abort post-terminate returns NOT_INITIALIZED");
    Check(sceSaveDataClearProgress() == SaveDataErrorNotInitialized, "clearProgress post-terminate returns NOT_INITIALIZED");
    std::filesystem::current_path(previous);
    std::error_code error;
    std::filesystem::remove_all(root, error);
    if (failures != 0) return 1;
    std::printf("savedata mount status tests passed\n");
    return 0;
}
